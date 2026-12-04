# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#WRITE#验证日版原位指令补丁并计算构建组合键
"""In-place IPS code mods for the verified Japanese MH4G 1.2 image."""
from __future__ import annotations

import bisect
import hashlib
import os
from pathlib import Path

import code_mods
from recomp.analysis import Analyzer, Image
from recomp.insn import OP, TRAP

IPS_NAMES = ("exefs/code.ips", "code.ips")
MAX_PATCH = 16 << 20
CONTROL = ("kind", "target", "target_mode", "pcexpr", "jt_kind", "jt_index", "jt_base")
NOP = {"arm": {0xE1A00000, 0xE320F000}, "thumb": {0x46C0, 0xBF00}}


def patch_files(folders):
    for folder in folders:
        files = code_mods.describe_mod(os.path.dirname(folder), os.path.basename(folder)).files
        if not files or any(name not in IPS_NAMES for name in files):
            raise code_mods.ModError(f"{os.path.basename(folder)}: MH4G 1.2 requires an IPS instruction patch.")
        yield next(Path(folder, name) for name in IPS_NAMES if name in files)


def records(data, text_size):
    if not data.startswith(b"PATCH"):
        raise code_mods.ModError("Invalid IPS header.")
    pos = 5
    while pos + 3 <= len(data):
        if data[pos:pos + 3] == b"EOF":
            if pos + 3 == len(data):
                return
            break
        if pos + 5 > len(data):
            break
        offset = int.from_bytes(data[pos:pos + 3], "big")
        size = int.from_bytes(data[pos + 3:pos + 5], "big")
        pos += 5
        if size:
            end = pos + size
            contents = data[pos:end]
        else:
            if pos + 3 > len(data):
                break
            size = int.from_bytes(data[pos:pos + 2], "big")
            end = pos + 3
            contents = data[pos + 2:end] * size
        if end > len(data) or not size:
            break
        if offset + size > text_size:
            raise code_mods.ModError(f"IPS write at {offset:#x} is outside the original instruction segment.")
        yield offset, contents
        pos = end
    raise code_mods.ModError("Malformed IPS records or unsupported IPS truncation.")


def read_patch(path):
    with path.open("rb") as f:
        data = f.read(MAX_PATCH + 1)
    if len(data) > MAX_PATCH:
        raise code_mods.ModError(f"{path}: IPS exceeds 16 MiB.")
    return data


def apply(code, paths, text_size):
    updated = bytearray(code)
    touched = []
    for path in paths:
        for offset, data in records(read_patch(path), text_size):
            updated[offset:offset + len(data)] = data
            touched.append((offset, offset + len(data)))
    return bytes(updated), sorted(touched)


def validate(code, patched, base, text_size, entries, ranges):
    """Resolve original ARM/Thumb instruction boundaries in the nearby known functions."""
    if not ranges:
        return
    original = Analyzer(Image(code, base, text_size))
    replacement = Analyzer(Image(patched, base, text_size))
    starts = sorted(a for a in entries if original.img.in_text(a))
    analyses = {}
    done = base
    for start_offset, end_offset in ranges:
        done = max(done, base + start_offset)
        while done < base + end_offset:
            done = validate_instruction(original, replacement, entries, starts, analyses, done)


def validate_instruction(original, replacement, entries, starts, analyses, addr):
    at = bisect.bisect_right(starts, addr)
    found = None
    # A previous function may own a branch target beyond the next entry.
    for start in reversed(starts[max(0, at - 16):at]):
        if start not in analyses:
            analyses[start] = original.analyze(start, entries[start], entries).insns
        insns = analyses[start]
        matching = next((insns[p] for p in range(addr, addr - 4, -1)
                         if p in insns and insns[p].next > addr), None)
        if matching:
            found = matching
            break
    if found is None:
        raise code_mods.ModError(f"Cannot locate an original instruction at {addr:#x}.")
    new = replacement.decode(found.addr, found.mode)
    noop = new.word in NOP[found.mode]
    same_control = all(getattr(found, field) == getattr(new, field) for field in CONTROL)
    if (found.kind == TRAP or new.kind == TRAP or found.size != new.size
            or (not same_control and not (noop and new.kind == OP))):
        raise code_mods.ModError(f"Unsupported control-flow or instruction-width change at {found.addr:#x}.")
    return found.next


def file_identity(path):
    path = os.path.abspath(path)
    stat = os.stat(path)
    return f"{path}\n{stat.st_size}\n{stat.st_mtime_ns // 1_000_000_000}\n"


def sha256_file(path):
    with open(path, "rb") as f:
        digest = hashlib.sha256()
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
        return digest.hexdigest()


def variant_key(game, update, lib_id, patches):
    signature = "mh4g-ips-v2\n" + lib_id + "\n" + file_identity(game) + file_identity(update)
    signature += "".join(hashlib.sha256(read_patch(patch)).hexdigest() + "\n" for patch in patches)
    return hashlib.sha256(signature.encode("utf-8")).hexdigest()

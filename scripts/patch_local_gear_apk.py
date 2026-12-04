#!/usr/bin/env python3
"""Make a side-by-side MH4G APK from the local 1.0.2 Gear build.

The APK can build the matching library on the phone or use a prebuilt one.
Align and sign the output separately, using the previous MH4G APK's signing
key when installing over it.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

from patch_gear_saves import patch_gear_saves
from gear_native_brand import patch_gear_native
from gear_jpn_menu import patch_gear_menus


ORIGINAL_SHA256 = "28ed78e3064fd8ab2eecf7c562f09bb461907b62ee2bd386558cfcf43a95f315"
MH4N = Path(__file__).resolve().parents[1] / "mh4n"
DEX_OFFSET = 0x23FAA
DEX_ORIGINAL = (
    "0fa0 0d09 1117 d700 0011 0231 110f 0238 0167 bdc0 0231 110d "
    "0238 0162 0213 0020 11a5 0209 1317 0000 0004 1131 1311 1139 0149"
)
DEX_MH4G = (
    "0fa0 0d09 bdc0 0213 0020 11a5 0209 1317 0000 0004 1131 1311 "
    "1139 0154 1117 d700 0011 1131 110f 1138 0014 0000 0000 0000 0000"
)
MANIFEST_VERSION_VALUE_OFFSET = 0x1428
BUILDER_ASSET = "assets/builder/tools.zip"
BUILDER_SCRIPTS = ("tools/android/phone_build.py", "tools/build_game.py", "tools/recomp/build.py")
BUILDER_CONFIG = (
    "config/mh4g-jpn-zh-onescreen-versions.json",
    "config/mh4g-jpn-zh-onescreen-entries.txt",
    "config/mh4g-jpn-zh-onescreen-hooks.txt",
    "config/mh4g-jpn-zh-onescreen-port-addresses.txt",
    "config/shifts/mh4g-jpn-zh-onescreen.txt",
)


def dex_words(text: str) -> bytes:
    return b"".join(struct.pack("<H", int(word, 16)) for word in text.split())


def patch_dump_prepare(data: bytes, offset: int = DEX_OFFSET) -> bytes:
    original, replacement = dex_words(DEX_ORIGINAL), dex_words(DEX_MH4G)
    end = offset + len(original)
    if len(replacement) != len(original) or data[offset:end] != original:
        raise ValueError("Dump.prepare does not match the expected Gear build")
    dex = bytearray(data)
    # Allow the Japanese program after checking its title type. The original
    # update validation and the existing USA/EUR checks follow this branch.
    dex[offset:end] = replacement
    dex[12:32] = hashlib.sha1(dex[32:]).digest()
    struct.pack_into("<I", dex, 8, zlib.adler32(dex[12:]))
    return bytes(dex)


def change_package(data: bytes, expected: int) -> bytes:
    old = "com.mh4u.gearui".encode("utf-16-le")
    new = "com.mh4g.gearui".encode("utf-16-le")
    if data.count(old) != expected:
        raise ValueError("unexpected package entries in the Gear APK")
    return data.replace(old, new)


def patch_manifest(data: bytes) -> bytes:
    manifest = bytearray(change_package(data, 2))
    offset = MANIFEST_VERSION_VALUE_OFFSET
    # A binary Android XML Res_value with type TYPE_INT_DEC and value 20.
    if manifest[offset:offset + 8] != bytes.fromhex("08 00 00 10 14 00 00 00"):
        raise ValueError("unexpected versionCode in the Gear APK")
    struct.pack_into("<I", manifest, offset + 4, 32)
    return bytes(manifest)


def patch_builder_zip(data: bytes, upgrade: bool = False) -> bytes:
    scripts = {name: (MH4N / name).read_bytes().replace(b"\r\n", b"\n") for name in BUILDER_SCRIPTS}
    dynamic_tools = ("tools/mh4g_ips.py", "tools/mh4g_dynamic.py", "tools/recomp/runtime/mh4g_dynamic.h",
                     "tools/recomp/runtime/mh4g_dynamic_glue.c")
    extra_names = dynamic_tools if upgrade else (*BUILDER_CONFIG, *dynamic_tools)
    extra = {name: (MH4N / name).read_bytes().replace(b"\r\n", b"\n") for name in extra_names}
    patched = io.BytesIO()
    with zipfile.ZipFile(io.BytesIO(data)) as original, zipfile.ZipFile(patched, "w") as output:
        names = set(original.namelist())
        if not names.issuperset(scripts) or names.intersection(extra):
            raise ValueError("unexpected entries in the original builder archive")
        for entry in original.infolist():
            contents = scripts[entry.filename] if entry.filename in scripts else original.read(entry)
            output.writestr(entry, contents)
        for name, contents in extra.items():
            entry = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            output.writestr(entry, contents)
    return patched.getvalue()


def rebuild_dex(original: zipfile.ZipFile, apktool: Path, java: str) -> bytes:
    from gear_dex_brand import brand_smali

    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        apk = work / "classes.apk"
        with zipfile.ZipFile(apk, "w") as minimal:
            for name in ("AndroidManifest.xml", "resources.arsc"):
                minimal.writestr(name, original.read(name))
            minimal.writestr("classes.dex", patch_gear_saves(patch_dump_prepare(original.read("classes.dex"))))
        tool = [java, "-Xmx320m", "-jar", str(apktool.resolve())]
        project = work / "decoded"
        subprocess.run([*tool, "d", "-r", str(apk), "-o", str(project)], check=True)
        brand_smali(project / "smali")
        rebuilt = work / "rebuilt.apk"
        subprocess.run([*tool, "b", str(project), "-o", str(rebuilt)], check=True)
        with zipfile.ZipFile(rebuilt) as result:
            return result.read("classes.dex")


def builder_library_id(bundle: bytes) -> bytes:
    # Compute exactly what the APK's own Python will compute on the phone.
    with tempfile.TemporaryDirectory() as temp, zipfile.ZipFile(io.BytesIO(bundle)) as tools:
        tools.extractall(temp)
        value = subprocess.check_output([sys.executable, Path(temp) / "tools/build_game.py", "--print-id"]).strip()
    if len(value) != 16 or any(c not in b"0123456789abcdef" for c in value):
        raise ValueError("invalid code library id from the bundled build tools")
    return value + b"\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    parser.add_argument("unsigned_output", type=Path)
    parser.add_argument("--apktool", required=True, type=Path, help="Apktool 2.11.1 JAR")
    parser.add_argument("--java", default="java", help="Java executable")
    parser.add_argument("--llvm-bin", type=Path, help="LLVM tools directory (defaults to PATH)")
    args = parser.parse_args()
    if hashlib.sha256(args.original.read_bytes()).hexdigest() != ORIGINAL_SHA256:
        parser.error("the source differs from the verified 1.0.2 Gear APK")
    with zipfile.ZipFile(args.original) as original:
        resources = change_package(original.read("resources.arsc"), 1)
        if resources.count(b"MH4U Gear") != 1:
            raise ValueError("unexpected app label in the Gear APK")
        builder = patch_builder_zip(original.read(BUILDER_ASSET))
        replacements = {
            "classes.dex": rebuild_dex(original, args.apktool, args.java),
            "lib/arm64-v8a/libmain.so": patch_gear_menus(
                patch_gear_native(original.read("lib/arm64-v8a/libmain.so")), args.llvm_bin),
            "AndroidManifest.xml": patch_manifest(original.read("AndroidManifest.xml")),
            "resources.arsc": resources.replace(b"MH4U Gear", b"MH4G Gear"),
            BUILDER_ASSET: builder,
            "assets/code_library_id.txt": builder_library_id(builder),
        }
        with zipfile.ZipFile(args.unsigned_output, "x") as output:
            for entry in original.infolist():
                name = entry.filename
                # The APK v3 signing block does not transfer to the new ZIP.
                data = replacements[name] if name in replacements else original.read(entry)
                output.writestr(entry, data)


if __name__ == "__main__":
    main()

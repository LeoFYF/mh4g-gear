#!/usr/bin/env python3
"""Builds the game's code library ON THE PHONE, for the native Android app's builder (Settings, Game folder, "Build on
this phone"): the same tools/build_game.py the PC scripts beside this file run, with the same arguments
(`--native --android`, the base game's shaders with --romfs, the code mod staged as the PC scripts stage it), so that
whatever the pipeline accepts and checks on a PC it accepts and checks here too.

    python3 phone_build.py --update UPDATE.cia [--game GAME.cci] [--game-mods FOLDER | --user-mods USER | --mod FOLDER]
                           --work DIR --dest FOLDER --cc COMPILER [--jobs N] [--expect-id ID] [--clean]

The code mods (they have to be the ones the game will run with): --game-mods, the game folder's mods/ as the app copies
it to the phone's user folder (the first build: nothing is copied yet); --user-mods, the app's user folder, whose
load/mods the game runs (every mod that is on, in load_order.txt's order); --mod, one mod's folder. Tools that know
build_game.py's --game-mods take the first two as they are (every code mod, a mod's exheader.bin...); older ones
build in the first code mod found, as the PC scripts did.

The app runs it with the CPython for Android it downloaded (python.org) and Zig's C compiler (PyPI's ziglang 0.13.0,
the one build_game.py fetches on Linux), through its two small launchers (app_native/builder/toolrun.c): --cc is the
launcher libzigcc.so in the app's native library folder.

Besides build_game.py's own output it prints lines for the app, each starting with "@@":
    @@id ID                     the code library id these tools give (the app compares it with its own first)
    @@stage NAME                extract, version, mods, recompile, shaders, compile, link, install
    @@progress NAME DONE TOTAL  how far a stage is
    @@error NAME MESSAGE        the stage that failed and why (the last line of a failed run)
    @@done PATH                 the library is in place, with its .id beside it

Resuming: the work folder stays between runs. The recompiled C is written only where it changed and an object is
compiled again only when its C is newer (tools/recomp/build.py), so a run cut short (the app closed, the phone too hot,
no battery) goes on from the objects already made; an object the cut left half written is found here and made again.
The library reaches --dest only whole (written beside it, then renamed), with its .id.
After successful installation, the phone retains the translation and object cache.
The Zig cache is retained unless explicitly cleared.
The stages before the compile (the extraction, the code mods, the analysis and the translation to C with its function
list, the geometry shaders: minutes of every core on a phone) are done again only when what they are made from changed:
once they are through, the work folder's inputs.txt keeps a hash of their inputs (the update and the game, the code
mods, these tools and the Python that runs them) and a list of the C they wrote; a run whose inputs give the same hash,
with that C still there, goes straight to compiling what is missing (build_game.py --compile-only). The C is the same as
a run from an empty work folder writes, and so is every object, save one: Zig 0.13's clang compiles one very large
function of the game code (f_00ce7920 with the single-screen mod) into one of a few objects from one run to the next,
cut or not (the app's launcher, toolrun.c, makes that less likely).

Everything this writes is made from the player's own game and stays on the phone.
"""
from __future__ import annotations

import argparse
import errno
import hashlib
import io
import os
import re
import shutil
import struct
import sys
import tempfile
import threading
import time
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
sys.path.insert(0, TOOLS)

import build_game  # noqa: E402
import mh4g_dynamic  # noqa: E402
import mh4g_ips  # noqa: E402

TITLE = "0004000000126300"
LIBRARY = "libmh4g_code_native.so"
# room the work folder needs: the recompiled C (about 330 MB), its objects (140 MB) and Zig's copies of them (140 MB)
WORK_SPACE = 800 << 20


def emit(line: str) -> None:
    sys.__stdout__.write(line + "\n")
    sys.__stdout__.flush()


# ---- the stages before the compile, kept between runs (the module's docstring; the MHGU port's phone_build.py the same)
STAMP = "inputs.txt"
WHOLE = 128 << 20      # a file up to this size is hashed whole (the update: 48 MB, under a second on a phone)...
END = 1 << 20          # ...a larger one (the game's .3ds: GBs, a minute to read) by its size, its date and its two ends
SMALL = 64 << 10       # in a mods folder: the files the code mods are made of, and small ones (an order, a switch),
CODE_NAMES = {"code.bin", "code.ips", "code.bps", "exheader.bin"}  # whole; the rest (romfs) by their sizes
# the tools as the app packs them (its scripts/pack_builder_tools.py: tools/ and config/ without the PC's research)
TOOL_TOPS = ("tools", "config")
TOOL_SKIP = {"__pycache__", "ghidra", "native", "harness", "tests"}


def file_digest(path: str) -> str:
    st = os.stat(path)
    h = hashlib.sha256()
    with open(path, "rb") as f:
        if st.st_size <= WHOLE:
            for block in iter(lambda: f.read(1 << 20), b""):
                h.update(block)
            return f"{st.st_size} {h.hexdigest()}"
        h.update(f.read(END))
        f.seek(-END, os.SEEK_END)
        h.update(f.read(END))
    return f"{st.st_size} {st.st_mtime_ns} {h.hexdigest()}"


def folder_digest(top: str | None, whole=lambda name, size: True, skip_dirs=(), skip_ext=()) -> str:
    """Every folder and file under top (relative names, in order): a file's bytes when whole(name, size), else its size."""
    if not top or not os.path.isdir(top):
        return "none"
    h = hashlib.sha256()
    for root, dirs, names in os.walk(top):
        dirs[:] = sorted(d for d in dirs if d not in skip_dirs)
        rel = os.path.relpath(root, top).replace(os.sep, "/")
        h.update(f"d {rel}\n".encode("utf-8", "surrogateescape"))
        for n in sorted(names):
            if skip_ext and n.endswith(skip_ext):
                continue
            path = os.path.join(root, n)
            size = os.path.getsize(path)
            h.update(f"f {rel}/{n} {file_digest(path) if whole(n, size) else size}\n".encode("utf-8", "surrogateescape"))
    return h.hexdigest()


def mods_digest(top: str | None) -> str:
    return folder_digest(top, lambda name, size: name.lower() in CODE_NAMES or size <= SMALL)


def tools_digest(translation_only=False) -> str:
    h = hashlib.sha256()
    # The bridge is injected after translation. Its bytes still key the linked product.
    skip = (".pyc", ".exe", ".dll", ".so") + (("boxmod.py",) if translation_only else ())
    for top in TOOL_TOPS:
        d = folder_digest(os.path.join(build_game.ROOT, top), skip_dirs=TOOL_SKIP, skip_ext=skip)
        h.update(f"{top} {d}\n".encode())
    return h.hexdigest()


def any_digest(path: str | None) -> str:
    return file_digest(path) if path and os.path.isfile(path) else "none"


def stamp_hash(lines: list[str]) -> str:
    return hashlib.sha256("\n".join(lines).encode("utf-8", "surrogateescape")).hexdigest()


def written(out: str) -> str:
    """What the stages before the compile left for it: the C (out/recomp/src, names and sizes) and the dump's header,
    which names the library."""
    h = hashlib.sha256()
    src = os.path.join(out, "recomp", "src")
    names = sorted(os.listdir(src)) if os.path.isdir(src) else []
    if "funcs.h" not in names or "table.c" not in names:
        return "none"
    for n in names:
        h.update(f"{n} {os.path.getsize(os.path.join(src, n))}\n".encode("utf-8", "surrogateescape"))
    exheader = os.path.join(out, "dump", "exheader.bin")
    h.update(file_digest(exheader).encode() if os.path.isfile(exheader) else b"no exheader")
    marker = os.path.join(out, "recomp", mh4g_dynamic.MARKER)
    h.update(file_digest(marker).encode() if os.path.isfile(marker) else b"no dynamic guards")
    return h.hexdigest()


def read_stamp(work: str) -> tuple[str, str]:
    try:
        with open(os.path.join(work, STAMP), encoding="utf-8", errors="replace") as f:
            first = f.readline().split()
        return (first[0], first[1]) if len(first) >= 2 else ("", "")
    except OSError:
        return "", ""


def write_stamp(work: str, inputs: str, made: str, lines: list[str]) -> None:
    path = os.path.join(work, STAMP)
    with open(path + ".part", "w", encoding="utf-8", errors="replace") as f:
        f.write(f"{inputs} {made}\n" + "\n".join(lines) + "\n")
    os.replace(path + ".part", path)


def drop_stamp(work: str) -> None:
    try:
        os.remove(os.path.join(work, STAMP))
    except OSError:
        pass


# The translation's steps (recompile(), then the geometry shaders) and the share of its time each takes, between what a
# PC (98 s: 35 the first analysis, 2 where its code is, 3 the data pointers, 12 the second analysis, 46 the writing of
# the C) and a Moto g06 of 4 GB, which swaps, measured (571 s: the code's place and the data pointers 149 of them): the
# progress of the stage "recompile" goes through them (Stages.translated, translation_progress)
TRANSLATION = (("first", 0.32), ("cover", 0.06), ("pointers", 0.06), ("second", 0.12), ("writing", 0.42),
               ("shaders", 0.02))


class Stages(io.TextIOBase):
    """build_game.py's output, passed on as it is, with the app's @@ lines for the stages it goes through."""

    PATTERNS = [
        (re.compile(r"^extracting "), "extract"),
        (re.compile(r"^version: "), "version"),
        (re.compile(r"^code mods: "), "mods"),
        (re.compile(r"^recompiling"), "recompile"),
        (re.compile(r"^geometry shaders"), "shaders"),
        (re.compile(r"^compiling with "), "compile"),
        (re.compile(r"^linked "), "link"),
    ]
    ANALYSED = re.compile(r"analysed (\d+)/(\d+)")

    def __init__(self):
        super().__init__()
        self.stage = "extract"
        self.buffer_ = ""
        self.on_stage = None
        self.steps = {}  # (the translation's steps, TRANSLATION: how far each is, 0 to 1)
        self.functions = 0
        self.said = None

    def writable(self):
        return True

    def write(self, s):
        sys.__stdout__.write(s)
        self.buffer_ += s
        while "\n" in self.buffer_:
            line, self.buffer_ = self.buffer_.split("\n", 1)
            self.line(line.strip())
        return len(s)

    def flush(self):
        sys.__stdout__.flush()

    def line(self, text):
        for pattern, stage in self.PATTERNS:
            if pattern.search(text) and stage != self.stage:
                self.set(stage)
        m = self.ANALYSED.search(text)
        if m:  # (recompile()'s own lines, of the second analysis: translation_progress says more, and sooner)
            self.translated("second", int(m.group(1)) / max(1, int(m.group(2))), int(m.group(2)))

    def set(self, stage):
        self.stage = stage
        emit(f"@@stage {stage}")
        if self.on_stage:
            self.on_stage(stage)

    def translated(self, step: str, done: float, functions: int = 0) -> None:
        """A step of the translation is this far (0 to 1, never back; the steps before it are through): @@progress
        recompile, in functions (the app shows "N / M functions"), the share of the translation done (TRANSLATION)."""
        names = [name for name, _ in TRANSLATION]
        if step not in names:
            return
        for name in names[:names.index(step)]:
            self.steps[name] = 1.0
        self.steps[step] = max(self.steps.get(step, 0.0), min(1.0, done))
        self.functions = max(self.functions, functions)
        part = sum(share * self.steps.get(name, 0.0) for name, share in TRANSLATION)
        total = self.functions or 1
        now = (min(total, round(part * total)), total)
        if now != self.said:
            self.said = now
            emit(f"@@progress recompile {now[0]} {now[1]}")


class Tail(io.TextIOBase):
    """stderr passed on as it is, its last 64 KB kept (a compiler's error, read after a failed compile)."""

    def __init__(self):
        super().__init__()
        self.text = ""

    def writable(self):
        return True

    def write(self, s):
        sys.__stderr__.write(s)
        self.text = (self.text + s)[-(64 << 10):]
        return len(s)

    def flush(self):
        sys.__stderr__.flush()


def whole_object(path: str) -> bool:
    """An ELF object whose section headers are all inside the file: one cut short while it was written isn't."""
    try:
        size = os.path.getsize(path)
        with open(path, "rb") as f:
            head = f.read(64)
        if len(head) < 64 or head[:4] != b"\x7fELF" or head[4] != 2:
            return False
        shoff = struct.unpack_from("<Q", head, 40)[0]
        shentsize, shnum = struct.unpack_from("<HH", head, 58)
        return shoff > 0 and shoff + shentsize * shnum <= size
    except OSError:
        return False


def drop_broken_objects(obj_dir: str) -> int:
    dropped = 0
    if os.path.isdir(obj_dir):
        for name in os.listdir(obj_dir):
            path = os.path.join(obj_dir, name)
            if name.endswith(".o") and not whole_object(path):
                os.remove(path)
                dropped += 1
    return dropped


class CompileProgress(threading.Thread):
    """While compiling: how many of the C files have their object (build.py prints only every 20 files)."""

    def __init__(self, recomp_dir: str):
        super().__init__(daemon=True)
        self.src = os.path.join(recomp_dir, "src")
        self.obj = os.path.join(recomp_dir, "obj")
        self.stop = threading.Event()

    def run(self):
        last = None
        while not self.stop.wait(3):
            try:
                with os.scandir(self.src) as listing:
                    sources = {entry.name[:-2]: entry.stat().st_mtime_ns
                               for entry in listing if entry.name.endswith(".c")}
                done = set()
                if os.path.isdir(self.obj):
                    with os.scandir(self.obj) as listing:
                        for entry in listing:
                            if not entry.name.endswith(".o"):
                                continue
                            source = entry.name.split("-", 1)[0]
                            if source in sources and entry.stat().st_mtime_ns >= sources[source]:
                                done.add(source)
                            elif source == "rc_dll":
                                done.add(source)
                now = (len(done), len(sources) + 1)  # (+1: rc_dll.c, the glue)
                if now != last:
                    emit(f"@@progress compile {now[0]} {now[1]}")
                    last = now
            except OSError:
                pass


def stage_mod(mod: str, user_dir: str) -> str:
    """The code mod as build_game.py reads it (load/mods/<title>, Azahar's layout), from the folder the player chose: a
    mods folder with 0004000000126300 in it (or a mod's folder with it inside), or the mod's own folder (with exefs):
    what the PC scripts beside this file take."""
    title = None
    for depth_dir in [mod] + sorted(os.path.join(mod, d) for d in os.listdir(mod) if os.path.isdir(os.path.join(mod, d))):
        for name in sorted(os.listdir(depth_dir)) if os.path.isdir(depth_dir) else []:
            if re.fullmatch(r"0004000[0eE]00126[13]00", name) and os.path.isdir(os.path.join(depth_dir, name)):
                title = os.path.join(depth_dir, name)
                break
        if title:
            break
    if title is None and os.path.isdir(os.path.join(mod, "exefs")):
        title = mod
    if title is None:
        raise SystemExit(f"there is no {TITLE} or exefs folder in {mod}")
    shutil.rmtree(user_dir, ignore_errors=True)
    dest = os.path.join(user_dir, "load", "mods", TITLE)
    os.makedirs(os.path.dirname(dest))
    shutil.copytree(title, dest)
    return title


def first_code_mod(mods_dir: str) -> str | None:
    """Older tools: the first folder of mods_dir (a mods/ folder or load/mods) with a title folder or exefs in it."""
    if not os.path.isdir(mods_dir):
        return None
    for name in sorted(os.listdir(mods_dir)):
        d = os.path.join(mods_dir, name)
        if not os.path.isdir(d) or name.startswith("."):
            continue
        if re.fullmatch(r"0004000[0eE]00126[13]00", name) or os.path.isdir(os.path.join(d, "exefs")):
            return mods_dir if re.fullmatch(r"0004000[0eE]00126[13]00", name) else d
        try:
            stage_probe = [n for n in os.listdir(d) if re.fullmatch(r"0004000[0eE]00126[13]00", n)]
        except OSError:
            stage_probe = []
        if stage_probe:
            return d
    return None


def install(lib: str, dest_dir: str) -> str:
    """The library and its .id into the player's folder, each written beside its place first and then renamed: a cut
    leaves the old pair or the new one, never half of one."""
    pairs = [(lib, os.path.join(dest_dir, LIBRARY)), (build_game.id_path(lib), os.path.join(dest_dir, build_game.id_path(LIBRARY)))]
    for src, dst in pairs:
        part = dst + ".part"
        shutil.copyfile(src, part)
        with open(part, "rb+") as f:
            os.fsync(f.fileno())
        os.replace(part, dst)
    return pairs[0][1]


def lean_recompile() -> None:
    """The translator's memory, given back as soon as it is no longer read, for a phone's few GB (the same C comes out):
     - recompile() analyses the code twice, the second time with the entry points found through data pointers, and the
       first analysis's functions and the sets made from them (every halfword the code covers) stay alive until it
       returns, through the second analysis and the writing of the C: they go once data_pointer_entries() has used them;
     - build_game.py keeps recompile()'s result, with every function of the second analysis, until it returns, so
       through the whole compile, and reads only the report and the problems from it: the functions go as soon as
       recompile() returns."""
    import gc
    rc = build_game.recompile
    original, cover_of, pointers = rc.recompile, rc.code_cover, rc.data_pointer_entries
    first = []

    def code_cover(funcs):
        first.append(funcs)
        return cover_of(funcs)

    def data_pointer_entries(img, an, segments, known, cover, fall_into, *rest, **kw):
        extra = pointers(img, an, segments, known, cover, fall_into, *rest, **kw)
        for held in (cover, fall_into):
            for s in held.values():
                s.clear()
        known.clear()
        for funcs in first:
            funcs.clear()
        first.clear()
        gc.collect()
        return extra

    def recompile(*a, **k):
        res = original(*a, **k)
        res.pop("funcs", None)
        gc.collect()
        return res
    rc.code_cover, rc.data_pointer_entries, rc.recompile = code_cover, data_pointer_entries, recompile

    # every decoded instruction keeps its C statements as strings, and most are the same few thousand texts
    # ("R(0) = R(1);"): one copy of each (sys.intern), the same strings and so the same C
    from recomp import arm, thumb

    def interned(decode):
        def wrapper(self, *a, **k):
            ins = decode(self, *a, **k)
            if ins.body:
                ins.body = [sys.intern(s) for s in ins.body]
            if ins.pcexpr:
                ins.pcexpr = sys.intern(ins.pcexpr)
            return ins
        return wrapper
    arm.ArmTranslator.decode = interned(arm.ArmTranslator.decode)
    thumb.ThumbTranslator.decode = interned(thumb.ThumbTranslator.decode)

    # Python's collector of reference cycles walks every object the analysis keeps (a phone of 4 GB swaps much of the
    # translator's 2.5 GB out, and a collection reads it all back); the translation makes no cycles worth collecting
    # (the same peak with it off, measured) and the collections above stay: off until the C is written
    def collected(run):
        def wrapper(*a, **k):
            was = gc.isenabled()
            gc.disable()
            try:
                return run(*a, **k)
            finally:
                if was:
                    gc.enable()
        return wrapper
    rc.recompile = collected(rc.recompile)


def translation_progress(tap: Stages) -> None:
    """The translation's progress as it goes (TRANSLATION), from inside recompile() (the same C comes out). Its first
    analysis, the data pointers and its writing of the C said nothing, only the second analysis did ("analysed N/M"):
    the screen sat at "Translate the game's code (10 %)" for minutes on a phone (reported as stuck at 10 %), then at
    30 % while the C was written. Now each step says how far it is about every 2 s (@@progress recompile), and the
    build's log gets a line at every tenth of a step."""
    from recomp import analysis
    from recomp import emit as emitter
    rc = build_game.recompile
    analyse_all, analyse = analysis.Analyzer.analyze_all, analysis.Analyzer.analyze
    pointers, function, recompile = rc.data_pointer_entries, emitter.FunctionEmitter.function, rc.recompile
    cover = rc.code_cover
    now = {"step": "", "done": 0, "of": 1, "functions": 0, "at": 0.0, "tenth": -1}
    words = {"first": "analysing the code", "cover": "where the code is", "pointers": "looking for code in the data",
             "second": "analysing it again", "writing": "writing the C", "shaders": "the geometry shaders"}

    def tell(force=False):
        t = time.monotonic()
        if not force and t - now["at"] < 2:
            return
        now["at"] = t
        part = min(1.0, now["done"] / max(1, now["of"]))
        tap.translated(now["step"], part, now["functions"] or (now["of"] if now["step"] in ("first", "second") else 0))
        tenth = int(part * 10)
        if tenth != now["tenth"]:
            now["tenth"] = tenth
            print(f"  translation: {words[now['step']]}, {now['done']} of {now['of']}", flush=True)

    def begin(step, of):
        now.update(step=step, done=0, of=max(1, of), tenth=-1)
        tell(True)

    def analyze_all(self, entries, progress=None):
        begin("second" if progress else "first", len(entries))
        funcs = analyse_all(self, entries, progress)
        now["done"] = now["of"] = len(funcs)
        if progress:
            now["functions"] = len(funcs)
        tell(True)
        return funcs

    def analyze(self, *a, **k):
        if now["step"] in ("first", "second"):
            now["done"] += 1
            tell()
        return analyse(self, *a, **k)

    class Counted:
        """The first analysis's functions as code_cover() walks them (values()), counted; the rest goes to the dict."""

        def __init__(self, funcs):
            self.funcs = funcs

        def values(self):
            for f in self.funcs.values():
                now["done"] += 1
                if now["done"] & 255 == 0:
                    tell()
                yield f

        def __getattr__(self, name):
            return getattr(self.funcs, name)

    def code_cover(funcs):  # (every halfword the first analysis's code covers: on a phone of 4 GB, a minute of swapping)
        begin("cover", len(funcs))
        return cover(Counted(funcs))

    def data_pointer_entries(img, an, segments, *rest, **k):
        # (it reads every word of the data segments, recompile.py's values(): those reads are counted, the analysis's
        # own reads of the code are not)
        ranges = [(start, start + size) for start, size in segments]
        begin("pointers", sum(size // 4 for _, size in segments))
        read = img.read32

        def counted(a):
            for lo, hi in ranges:
                if lo <= a < hi:
                    now["done"] += 1
                    if now["done"] & 4095 == 0:
                        tell()
                    break
            return read(a)
        try:
            img.read32 = counted
        except AttributeError:  # (an Image that takes no attribute of its own: not counted)
            pass
        try:
            found = pointers(img, an, segments, *rest, **k)
        finally:
            if img.__dict__.get("read32") is counted:
                del img.read32
        now["done"] = now["of"]
        tell(True)
        return found

    def written(self, f):
        if now["step"] != "writing":
            begin("writing", now["functions"])
        now["done"] += 1
        tell()
        return function(self, f)

    def recompiled(*a, **k):
        res = recompile(*a, **k)
        begin("shaders", 1)  # (build_game.py's next: the version's table, then the geometry shaders, read from the game)
        return res
    analysis.Analyzer.analyze_all, analysis.Analyzer.analyze = analyze_all, analyze
    emitter.FunctionEmitter.function = written
    rc.code_cover, rc.data_pointer_entries, rc.recompile = code_cover, data_pointer_entries, recompiled


def mobile_title(path):
    """Read the same container headers as the launcher, without unpacking the game."""
    reader = build_game.extract_ncch
    with open(path, "rb") as stream:
        kind = reader.detect(stream)
        cia = reader.cia_content0(stream) if kind == "cia" else None
        base = reader.ncsd_partition0(stream)[0] if kind == "ncsd" else cia.offset if cia else 0
        ncch = reader.parse_ncch(stream, base)
        sci = reader._read_at(stream, base + 0x200, 0x200) if ncch.exheader_size else b""
    return ncch, cia, sci


def mh4g_profile_options(args):
    """Activate only the verified Japanese update; build_game checks its decompressed code hash."""
    game_id = 0x000400000011D700
    update_id = 0x0004000E0011D700
    update, cia, sci = mobile_title(args.update)
    game = mobile_title(args.game) if args.game else None
    titles = {update.program_id, cia.title_id if cia else 0, game[0].program_id if game else 0}
    if titles.isdisjoint((game_id, update_id)):
        return []

    prefix = os.path.join(build_game.ROOT, build_game.MH4G_PROFILE)
    catalog = prefix + "-versions.json"
    profile = build_game.game_version.find("jpn_mh4g", build_game.game_version.load_versions(catalog))
    if (not cia or cia.title_id != update_id or cia.title_version != profile["title_version"]
            or update.program_id not in (game_id, update_id) or cia.encrypted or not update.no_crypto
            or hashlib.sha1(sci).hexdigest() != profile["exheader_sci_sha1"]):
        raise SystemExit("This MH4G profile needs the matching decrypted Japanese 1.2 Chinese update CIA.")
    if (not game or game[0].program_id != game_id or not game[0].no_crypto or not game[0].romfs_size
            or (game[1] and (game[1].title_id != game_id or game[1].encrypted))):
        raise SystemExit("Choose the decrypted Japanese MH4G base game beside its matching 1.2 update.")
    return ["--versions", catalog, "--extra", prefix + "-entries.txt",
            "--port-addresses", prefix + "-port-addresses.txt", "--hooks", prefix + "-hooks.txt", "--tunables", ""]


def mh4g_selection(args, lib_id):
    game_mods = args.game_mods or args.mod
    options = argparse.Namespace(game_mods=game_mods, mods=args.user_mods, no_mods=False, native=True, install=None)
    folders = build_game.mod_folders(options, 0x000400000011D700)
    patches = list(mh4g_ips.patch_files(folders))
    if args.mod and not patches:
        raise SystemExit("The selected folder has no Japanese MH4G IPS patch.")
    key = mh4g_ips.variant_key(args.game, args.update, lib_id, patches)
    options = ["--game-mods", game_mods] if game_mods else ["--mods", args.user_mods] if args.user_mods else ["--no-mods"]
    return key, patches, options


def cached_variant(folder, lib_id):
    path = os.path.join(folder, LIBRARY)
    try:
        with open(build_game.id_path(path), encoding="ascii") as f:
            if f.read().strip() != lib_id:
                return None
        with open(os.path.join(folder, "sha256.txt"), encoding="ascii") as f:
            return path if f.read().strip() == mh4g_ips.sha256_file(path) else None
    except (OSError, UnicodeError):
        return None


def keep_variant(lib, folder):
    parent = os.path.dirname(folder)
    os.makedirs(parent, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as temp:
        cached = install(lib, temp)
        with open(os.path.join(temp, "sha256.txt"), "w", encoding="ascii") as f:
            f.write(mh4g_ips.sha256_file(cached) + "\n")
            f.flush()
            os.fsync(f.fileno())
        if os.path.isdir(folder):
            shutil.rmtree(folder)
        os.replace(temp, folder)
    return os.path.join(folder, LIBRARY)


def place_variant(lib, dest, patches):
    # Preserve a manually imported or already built base library as the fallback.
    if not patches:
        old=os.path.join(dest,LIBRARY)
        if os.path.isfile(old):
            backup=os.path.join(dest,'wardrobe-backup')
            os.makedirs(backup,exist_ok=True)
            for src in (old,build_game.id_path(old)):
                dst=os.path.join(backup,os.path.basename(src))
                if os.path.isfile(src) and not os.path.exists(dst):
                    shutil.copyfile(src,dst+'.tmp')
                    if mh4g_ips.sha256_file(src)!=mh4g_ips.sha256_file(dst+'.tmp'):raise OSError('Library backup mismatch')
                    os.replace(dst+'.tmp',dst)
        # Commit the validated library last. Its ID is identical on supported upgrades.
        target_id = build_game.id_path(old)
        stage = old + ".part"
        shutil.copyfile(lib, stage)
        if mh4g_ips.sha256_file(stage) != mh4g_ips.sha256_file(lib):
            raise OSError("Library verification failed")
        shutil.copyfile(build_game.id_path(lib), target_id + ".part")
        previous = None
        if os.path.isfile(target_id):
            with open(target_id, "rb") as f:
                previous = f.read()
        os.replace(target_id + ".part", target_id)
        try:
            os.replace(stage, old)
        except OSError:
            if previous is None:
                os.unlink(target_id)
            else:
                with open(target_id + ".part", "wb") as f:
                    f.write(previous)
                os.replace(target_id + ".part", target_id)
            raise
        return old
    if not os.path.isfile(os.path.join(dest, LIBRARY)):
        install(lib, dest)
    return lib


def installed_standard(path, lib_id):
    """Inspect the existing module without loading it or relying on a sidecar.
    Require a matching ABI and original text, never a wardrobe-specific export.
    Stripped modules without proof of their text are left in place for the runtime.
    """
    try:
        sidecar = build_game.id_path(path)
        if os.path.isfile(sidecar):
            with open(sidecar, encoding="ascii") as meta:
                if meta.read(128).strip() != lib_id:
                    return False
        with open(path, "rb") as src:
            size = os.fstat(src.fileno()).st_size

            def read(offset, length):
                if offset < 0 or length < 0 or offset + length > size or length > 8 << 20:
                    raise ValueError("invalid ELF range")
                src.seek(offset)
                data = src.read(length)
                if len(data) != length:
                    raise ValueError("short ELF read")
                return data

            head = read(0, 64)
            if head[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<HH", head, 16) != (3, 183):
                return False
            shoff = struct.unpack_from("<Q", head, 40)[0]
            stride, count = struct.unpack_from("<HH", head, 58)
            if stride != 64 or not 1 <= count <= 256:
                return False
            sections = list(struct.iter_unpack("<IIQQQQIIQQ", read(shoff, count * stride)))
            wanted = {b"rc_library_id": lib_id.encode("ascii") + b"\0",
                      b"rc_game_version": b"jpn_mh4g\0",
                      b"rc_build_mode": struct.pack("<I", 1),
                      b"rc_text_crc32": struct.pack("<I", 0xabc3b6db),
                      b"rc_title_id": struct.pack("<Q", 0x000400000011D700)}
            init = False
            for section in sections:
                if section[1] not in (2, 11) or section[9] != 24:
                    continue
                strings = sections[section[6]]
                labels = read(strings[4], strings[5])
                for name, _, _, index, addr, length in struct.iter_unpack("<IBBHQQ", read(section[4], section[5])):
                    if not 0 < index < count:
                        continue
                    key = labels[name:name + 32].split(b"\0", 1)[0]
                    owner = sections[index]
                    pos = addr - owner[3]
                    if pos < 0 or pos + length > owner[5] or owner[4] + owner[5] > size:
                        continue
                    if key == b"rc_code_init" and section[1] == 11 and owner[2] & 4:
                        init = True
                    if key in wanted:
                        expected = wanted[key]
                        if length < len(expected) or read(owner[4] + pos, len(expected)) != expected:
                            return False
                        del wanted[key]
            return init and not wanted
    except (OSError, IndexError, ValueError, struct.error):
        return False




def compatible(path):
    # The loader validates the normal library ABI. Never require a feature-specific symbol.
    checker = build_game.rbuild
    previous = checker.ANDROID_IMPORTS
    try:
        checker.ANDROID_IMPORTS = previous | {"dlopen", "dlsym"}  # historical direct-entry builds
        return not checker.android_library_problems(path, LIBRARY)
    except (OSError, ValueError, IndexError, struct.error):
        return False
    finally:
        checker.ANDROID_IMPORTS = previous


class CacheIssue(Exception):
    """A cache miss is not a bad game directory."""


def cache_record(work, lines, made):
    """Inspect only the non-sensitive structure of a previous build in the log."""
    code, output = read_stamp(work)
    if not code:
        return "stamp-missing" if not os.path.isfile(os.path.join(work, STAMP)) else "stamp-invalid"
    try:
        with open(os.path.join(work, STAMP), encoding="utf8") as src:
            previous = src.read().splitlines()[1:]
    except (UnicodeError, OSError):
        return "stamp-unreadable"
    if len(previous) != len(lines) or stamp_hash(previous) != code:
        return "stamp-incomplete"
    if output == "none" or made == "none":
        return "source-missing"
    if output != made:
        return "output-changed"
    if code == stamp_hash(lines):
        return "exact"
    if legacy_stamp(work, lines):
        return "legacy"
    changed = []
    for i, name in enumerate(("tools", "python", "update", "game", "mods")):
        if previous[i] != lines[i]:
            if i in (2, 3) and previous[i].split()[-1] == lines[i].split()[-1]:
                name += "-path-or-date"
            changed.append(name)
    return "changed-" + "+".join(changed)


def cache_inventory(recomp, reason):
    src = os.path.join(recomp, "src")
    obj = os.path.join(recomp, "obj")
    sources = [n for n in os.listdir(src) if n.endswith(".c")] if os.path.isdir(src) else []
    objects = [n for n in os.listdir(obj) if n.endswith(".o") and whole_object(os.path.join(obj, n))] if os.path.isdir(obj) else []
    saved = os.path.join(obj, "recomp.h.sha1")
    status = "missing"
    if os.path.isfile(saved):
        with open(os.path.join(build_game.rbuild.RUNTIME, "recomp.h"), "rb") as h, open(saved, "rb") as old:
            status = "match" if hashlib.sha1(h.read()).hexdigest().encode() == old.read().strip() else "different"
    print(f"cache: reason={reason} sources={len(sources)} objects={len(objects)} header={status}", flush=True)
    return len(sources), len(objects), status


def reuse_checked_objects(before, after):
    """Called after translation and box injection. Preserve the old tree and its stamp."""
    from pathlib import Path
    old, new = Path(before), Path(after)
    if not (old/"src/funcs.h").is_file() or (old/"src/funcs.h").read_bytes() != (new/"src/funcs.h").read_bytes():
        raise CacheIssue("翻译接口不同，无法安全复用原目标文件。")
    objects = new/"obj"
    objects.mkdir(exist_ok=True)
    count = 0
    for source in (new/"src").glob("*.c"):
        prior = old/"src"/source.name
        if not prior.is_file() or source.stat().st_size != prior.stat().st_size:
            continue
        if mh4g_ips.sha256_file(source) != mh4g_ips.sha256_file(prior):
            continue
        matched = False
        for item in (old/"obj").glob(source.stem + "-*.o"):
            if item.stat().st_mtime_ns < prior.stat().st_mtime_ns or not whole_object(item):
                continue
            # The driver also requires the exact compiler/flags variant suffix.
            target = objects/item.name
            if target.exists():
                continue
            try:
                os.link(item, target)
            except OSError:
                shutil.copy2(item, target)
            matched = True
        if matched:
            os.utime(source, ns=(prior.stat().st_atime_ns, prior.stat().st_mtime_ns))
            count += 1
    print(f"cache: byte-identical units={count}", flush=True)
    if count < 100:
        raise CacheIssue(f"核对后仅 {count} 个单元可复用，已停止。")
    shutil.copy2(old/"obj/recomp.h.sha1", objects/"recomp.h.sha1")




def legacy_stamp(work, lines):
    # Pinned tool trees from the signed releases. All translator/runtime files match.
    for digest in ("b6caadbaa3556db3979576073a987ffbe7d9aa4003f51d05f283ccea4dcaafde",
                   "2c8d030f8ba446af612116fff16e14295358f8fa3fd741c6e451ee6974a2dcfe",
                   "01b087d5e572caa19bd656a06ab46b7ed578c98caaf92905fd84cc5a880a0a02"):
        old = [lines[0].rsplit(" ", 1)[0] + " " + digest, *lines[1:]]
        if read_stamp(work)[0] == stamp_hash(old):
            return True
    return False


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--update", required=True, help="the decrypted update .cia (or the game itself for a version without one)")
    ap.add_argument("--game", help="the base game's decrypted .3ds/.cci: its geometry shaders go into the library")
    ap.add_argument("--mod", help="a code mod to build in (the mods folder or the mod's own folder)")
    ap.add_argument("--game-mods", help="the game folder's mods/: its code mods, as the app copies them")
    ap.add_argument("--user-mods", help="the app's user folder: the mods on in its load/mods, as the game runs them")
    ap.add_argument("--work", required=True, help="the work folder (kept between runs to go on where one stopped)")
    ap.add_argument("--dest", required=True, help="the folder the library and its .id go to (the game's folder)")
    ap.add_argument("--cc", required=True, help="the C compiler (the app's libzigcc.so)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    ap.add_argument("--expect-id", default="", help="the id the app wants: anything else stops before the long part")
    ap.add_argument("--clean", action="store_true", help="once the library is in place, delete the work folder (its C, "
                    "objects and Zig's cache: about 600 MB; a run after that starts from the beginning)")
    ap.add_argument("--allow-full", action="store_true")
    args = ap.parse_args(argv)
    permit = os.path.join(args.dest, ".gear-full-once")
    if os.path.isfile(permit):
        import time as clock
        args.allow_full |= 0 <= clock.time() - os.stat(permit).st_mtime < 1800
        os.unlink(permit)
    # Keep the ABI-hashed compiler driver identical to the installed release.
    driver = build_game.rbuild
    original = getattr(driver.compile_one, "original", driver.compile_one)

    def compile_one(cc, source, obj, flags):
        if not args.allow_full:
            suffix = os.path.basename(obj).rsplit("-", 1)[-1]
            siblings = os.listdir(os.path.dirname(obj))
            if sum(n.endswith("-" + suffix) for n in siblings) < 100:
                raise CacheIssue("编译选项对应的目标文件不足，无法安全增量更新。")
        temp = obj + ".part"
        result = original(cc, source, temp, flags)
        if not result[2]:
            os.replace(temp, obj)
        return result
    compile_one.original = original
    driver.compile_one = compile_one

    t0 = time.time()
    tap = Stages()
    emit(f"@@pid {os.getpid()}")
    lib_id = build_game.code_library_id(True, False)
    emit(f"@@id {lib_id}")
    if args.expect_id and args.expect_id != lib_id:
        emit(f"@@error tools these tools make libraries with id {lib_id}, the app wants {args.expect_id}")
        return 1
    try:
        os.makedirs(args.work, exist_ok=True)
        profile = mh4g_profile_options(args)
        variant = None
        if profile:
            tap.set("mods")
            key, patches, options = mh4g_selection(args, lib_id)
            variant = os.path.join(args.work, "variants", key)
            if not patches:
                # An installed standard library is independent of wardrobe or MOD updates.
                # Only an explicit full build may replace an unverified existing file.
                active = os.path.join(args.dest, LIBRARY)
                if os.path.isfile(active):
                    if installed_standard(active, lib_id):
                        tap.set("install")
                        print("保留已有标准库，不改写库文件。幻化由宿主和模组管理。")
                        emit(f"@@done {active}")
                        return 0
                    if not args.allow_full:
                        raise CacheIssue("现有库无法核实，未替换。安装幻化 MOD 无需创建游戏库。")
                variant = os.path.join(args.work, "wardrobe-v4", key)
                # Reuse previously validated builds without rewriting their contents.
                old = cached_variant(variant, lib_id) if legacy_stamp(args.work, [
                    f"tools {lib_id} legacy", "python " + " ".join(sys.version.split()),
                    f"update {args.update} {any_digest(args.update)}",
                    f"game {args.game} {any_digest(args.game)}", f"mh4g IPS variant {key}"]) else None
                signature = stamp_hash([key, tools_digest(), any_digest(args.cc),
                                        any_digest(args.update), any_digest(args.game)])
                variant = os.path.join(args.work, "wardrobe-incremental", signature)
            cached = None if args.clean else cached_variant(variant, lib_id)
            if not patches and not args.clean:
                previous_key = stamp_hash([key, "9c57feb00b8f9549df8ff972ac19d3219cd0271093d1cc0f61c59d190c01ce2a",
                                           any_digest(args.cc), any_digest(args.update), any_digest(args.game)])
                cached = cached or cached_variant(os.path.join(args.work, "wardrobe-incremental", previous_key), lib_id) or old
                if cached and not compatible(cached):
                    cached = None
                active = os.path.join(args.dest, LIBRARY)
                if cached and os.path.isfile(active) and mh4g_ips.sha256_file(active) == mh4g_ips.sha256_file(cached) and os.path.isfile(build_game.id_path(active)):
                    with open(build_game.id_path(active)) as f:
                        if f.read().strip() == lib_id:
                            tap.set("install")
                            emit(f"@@done {active}")
                            return 0
            if cached:
                tap.set("install")
                print("Reusing the finished library for this IPS combination; no analysis, compilation or linking.")
                emit(f"@@done {place_variant(cached, args.dest, patches)}")
                return 0
        tap.set("extract")
        free = shutil.disk_usage(args.work).free
        out = os.path.join(args.work, "game")
        recomp = os.path.join(out, "recomp")
        have = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(args.work) for f in fs)
        if free + have < WORK_SPACE:
            emit(f"@@error space {(WORK_SPACE - have - free) >> 20} MB more free space needed")
            return 1
        # Check first. Do not discard any original objects while diagnosing a cache.
        if args.allow_full:
            drop_broken_objects(os.path.join(recomp, "obj"))
        if not os.access(args.dest, os.W_OK):
            emit(f"@@error dest can't write in {args.dest}")
            return 1

        # the stages before the compile: kept from the last run if they were made from the same files and tools
        if profile:
            mods = f"mh4g IPS variant {key}"
        elif args.game_mods:
            mods = f"game-mods {args.game_mods} {mods_digest(args.game_mods)}"
        elif args.user_mods:
            mods = f"user-mods {args.user_mods} {mods_digest(os.path.join(args.user_mods, 'load', 'mods'))}"
        else:
            mods = f"mod {args.mod} {mods_digest(args.mod)}" if args.mod else "mods none"
        lines = [f"tools {lib_id} {tools_digest(translation_only=True)}", "python " + " ".join(sys.version.split()),
                 f"update {args.update} {any_digest(args.update)}", f"game {args.game} {any_digest(args.game)}", mods]
        inputs = stamp_hash(lines)
        record_dir = args.work
        recovery = None
        if not args.allow_full:
            ref = os.path.join(args.work, "checked-" + inputs + ".txt")
            try:
                with open(ref, encoding="ascii") as f:
                    name = f.read(128)
                checked = os.path.join(args.work, name)
                if re.fullmatch(r"checked-[a-z0-9_]+", name) and cache_record(
                        checked, lines, written(os.path.join(checked, "game"))) == "exact":
                    record_dir = checked
                    out = os.path.join(record_dir, "game")
                    recomp = os.path.join(out, "recomp")
            except (OSError, UnicodeError):
                pass
        reason = cache_record(record_dir, lines, written(out))
        sources, objects, header_status = cache_inventory(recomp, reason)
        reuse = reason == "exact" or (profile and not patches and reason == "legacy")
        # Never link old feature-instrumented C units into a new standard library.
        injected = os.path.exists(os.path.join(recomp, "src", "wardrobe_call.c"))
        if injected:
            reuse = False
            if args.allow_full:
                record_dir = tempfile.mkdtemp(prefix="standard-", dir=args.work)
                out = os.path.join(record_dir, "game")
                recomp = os.path.join(out, "recomp")
        if not args.allow_full:
            if not objects:
                raise CacheIssue("未找到完整目标文件。仅有 .so 或翻译记录不能增量更新。")
            if not sources:
                raise CacheIssue(f"找到 {objects} 个目标文件，但缺少翻译源文件，无法核对。")
            if header_status != "match":
                detail = "缺少运行库校验记录" if header_status == "missing" else "运行库接口已改变"
                raise CacheIssue(f"{detail}，找到 {objects} 个目标文件，无法安全复用。")
            if objects < 100:
                raise CacheIssue(f"仅有 {objects} 个完整目标文件，无法完成增量更新。")
            objdir = os.path.join(recomp, "obj")
            damaged = any(n.endswith(".o") and not whole_object(os.path.join(objdir,n)) for n in os.listdir(objdir))
            if not reuse or damaged:
                if not profile or patches:
                    raise CacheIssue("此代码模组组合没有匹配缓存。请先关闭额外 IPS 并重试。")
                if free < WORK_SPACE:
                    raise CacheIssue("复核旧缓存需额外临时空间。请释放至少 800 MB 后重试。")
                # Re-translate separately, never replace or delete the previous cache.
                recovery = recomp
                record_dir = tempfile.mkdtemp(prefix="checked-", dir=args.work)
                out = os.path.join(record_dir, "game")
                recomp = os.path.join(out, "recomp")
                reuse = False
                print("cache: validating generated sources separately before incremental compile", flush=True)
                print("旧记录无法直接复用，正在单独复核翻译结果，只编译变化的单元。", flush=True)
        if reuse:
            print(f"inputs as the last run's ({time.time() - t0:.1f} s to check): its translation is kept, on to the compile")
        elif args.allow_full:
            drop_stamp(record_dir)

        cmd = ["--dump", args.update, "--native", "--android", "--cc", args.cc, "--out", out, "-j", str(args.jobs)]
        if args.game:
            cmd += ["--romfs", args.game]
        # (build_game.py with --game-mods also reads every mod of a user folder that is on: mh4n feat-4ucode)
        whole = hasattr(build_game, "mod_folders")
        single = args.mod
        tap.set("extract")
        if profile:
            cmd += profile + options
            single = None
        elif args.game_mods and whole:
            cmd += ["--game-mods", args.game_mods]
            print(f"code mods of {args.game_mods}")
        elif args.user_mods and whole:
            cmd += ["--mods", args.user_mods]
            print(f"code mods that are on in {os.path.join(args.user_mods, 'load', 'mods')}")
        elif args.game_mods:
            single = first_code_mod(args.game_mods)
        elif args.user_mods:
            single = first_code_mod(os.path.join(args.user_mods, "load", "mods"))
        if single and not (whole and (args.game_mods or args.user_mods)):
            if not reuse:  # (the compile alone doesn't read it)
                tap.set("mods")
                title = stage_mod(single, os.path.join(args.work, "mods"))
                print(f"code mod from {title}")
            cmd += ["--mods", os.path.join(args.work, "mods")]
        elif not profile and "--game-mods" not in cmd and "--mods" not in cmd:
            cmd += ["--no-mods"]
        tap.set("extract")

        if reuse:
            cmd += ["--compile-only"]
        else:
            lean_recompile()
            translation_progress(tap)
        progress = CompileProgress(recomp)

        def on_stage(stage):
            if stage != "compile" or progress.is_alive():
                return
            if recovery:
                reuse_checked_objects(recovery, recomp)
            # Preserve a resumable state even on link failure.
            write_stamp(record_dir, inputs, written(out), lines)
            if recovery:
                # Preserve the recovered tree as an alternative for a future link or interrupted run.
                ref = os.path.join(args.work, "checked-" + inputs + ".txt")
                with open(ref + ".part", "w", encoding="ascii") as f:
                    f.write(os.path.basename(record_dir))
                os.replace(ref + ".part", ref)
            print(f"compiling from {time.time() - t0:.1f} s after the start")
            progress.start()
        tap.on_stage = on_stage
        sys.stdout = tap
        try:
            errors = Tail()
            sys.stderr = errors
            try:
                build_game.main(cmd)
            except SystemExit as e:
                # Zig's cache with an object gone that its record still names: a compile of the same C again fails with
                # "cannot open .../zig-cache/o/.../X.o" (a Galaxy S25 Ultra, after some seventy cuts of one build by the
                # heat rule). Move the broken cache aside without deleting it.
                zig_cache = os.path.join(args.work, "zig-cache")
                if e.code in (0, None) or tap.stage != "compile" or "zig-cache" not in errors.text or \
                        not os.path.isdir(zig_cache):
                    raise
                print("Zig cache incomplete; preserving it separately and retrying.")
                os.rename(zig_cache, zig_cache + ".previous-" + str(time.time_ns()))
                build_game.main(cmd if "--compile-only" in cmd else cmd + ["--compile-only"])
        finally:
            progress.stop.set()
            sys.stdout, sys.stderr = sys.__stdout__, sys.__stderr__
        lib = os.path.join(recomp, "android", LIBRARY)
        tap.set("install")
        if variant and mh4g_selection(args, lib_id)[0] != key:
            raise SystemExit("The game or active IPS patches changed during the build. Try again.")
        if profile and not patches:
            if signature != stamp_hash([key, tools_digest(), any_digest(args.cc),
                                        any_digest(args.update), any_digest(args.game)]):
                raise SystemExit("构建输入已改变，已保留旧库")
            if not compatible(lib):
                raise SystemExit("标准游戏库校验失败，已保留旧库")
            write_stamp(record_dir, inputs, written(out), lines)
        if variant and not args.clean:
            placed = place_variant(keep_variant(lib, variant), args.dest, patches)
        else:
            placed = install(lib, args.dest)
        if args.clean:
            shutil.rmtree(args.work, ignore_errors=True)
        else:
            print("kept the translation and compiler objects for future builds")
        emit(f"@@done {placed}")
        return 0
    except CacheIssue as e:
        emit(f"@@error cache {e} 已保留旧库和缓存。需要时返回游戏文件页，选择「创建游戏库」→「允许完整构建」。")
        return 1
    except SystemExit as e:
        if e.code in (0, None):
            return 0
        message = str(e.code) if not isinstance(e.code, int) else f"stopped with code {e.code}"
        emit(f"@@error {tap.stage} {' '.join(message.split())}")
        return 1
    except OSError as e:
        traceback.print_exc()
        kind = "space" if e.errno == errno.ENOSPC else tap.stage
        emit(f"@@error {kind} {e}")
        return 1
    except MemoryError:
        emit(f"@@error memory {tap.stage}")
        return 1
    except Exception as e:  # noqa: BLE001 (any other failure: the app shows it, the log has the traceback)
        traceback.print_exc()
        emit(f"@@error {tap.stage} {type(e).__name__}: {' '.join(str(e).split())}")
        return 1


if __name__ == "__main__":
    t0 = time.time()
    code = main()
    print(f"({time.time() - t0:.0f} s)")
    sys.exit(code)

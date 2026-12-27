#!/usr/bin/env python3
"""Build a local ARM64 code library for the verified MH4G 1.2 Chinese update.

The same two layout hooks, game version, addresses and ID are used on the phone.
An optional local USA update checks the region mapping against both images.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MH4N = ROOT / "mh4n"
sys.path.insert(0, str(MH4N / "tools"))

import build_game
import codebin2elf
import exheader
import extract_ncch
from android import phone_build


def read_update(path: Path):
    with path.open("rb") as stream:
        content = extract_ncch.cia_content0(stream)
        base = content.offset
        ncch = extract_ncch.parse_ncch(stream, base)
        if not ncch.no_crypto:
            raise ValueError(f"{path}: update is encrypted")
        raw_header = extract_ncch._read_at(stream, base + 0x200, extract_ncch.EXHEADER_FULL_SIZE)
        header = exheader.parse(raw_header)
        exefs = extract_ncch._read_at(stream, base + ncch.exefs_offset, ncch.exefs_size)
    code = codebin2elf.load_code(header, extract_ncch.exefs_files(exefs)[".code"])
    return content, raw_header, header, code


def prepare(args):
    opts = phone_build.mh4g_profile_options(argparse.Namespace(
        game=args.mh4g_game, update=args.mh4g_update, mod=None, game_mods=None, user_mods=None,
    ))
    if not opts:
        raise ValueError("expected the Japanese MH4G game and its matching Chinese 1.2 update")
    if args.mh4u_update:
        from verify_mh4g_onescreen import verify_images
        verify_images(read_update(args.mh4u_update)[3], read_update(args.mh4g_update)[3])
    return opts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mh4u-update", type=Path, help="optionally recheck the mapping with your local USA 1.3.0 update")
    parser.add_argument("--mh4g-update", type=Path, required=True)
    parser.add_argument("--mh4g-game", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cc", help="Clang with LLD, or use --fetch-compiler")
    parser.add_argument("--fetch-compiler", action="store_true")
    parser.add_argument("-j", "--jobs", type=int, default=6)
    args = parser.parse_args()
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    args.output = args.output.resolve()
    profile = prepare(args)
    installed = args.output / "recomp" / "android" / "libmh4g_code_native.so"
    if installed.exists():
        if not phone_build.installed_standard(installed, build_game.code_library_id(True, False)):
            raise SystemExit('Existing output cannot be verified. Preserved it. Choose a new directory for a separate build.')
        print("Existing library preserved. GearWardrobe requires no library build. Use a new output for a separate build.")
        return 0
    command = [
        "--dump", str(args.mh4g_update), "--romfs", str(args.mh4g_game),
        "--out", str(args.output), "--android", "--native", *profile, "-j", str(args.jobs),
    ]
    if args.cc:
        command.extend(["--cc", args.cc])
    if args.fetch_compiler:
        command.append("--fetch-compiler")
    return build_game.main(command)


if __name__ == "__main__":
    raise SystemExit(main())

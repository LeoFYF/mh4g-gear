#!/usr/bin/env python3
"""Build the public MH4G Gear APK from the official MH4U Android 1.0.2 release."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
import zipfile
import zlib

from gear_dex_brand import brand_smali
from gear_official_host import patch_official_host
from gear_public_locale import OFL_SHA256, sha256
from patch_local_gear_apk import BUILDER_ASSET, builder_library_id, patch_builder_zip, patch_dump_prepare

OFFICIAL_APK_SHA256 = "cec830b501f53359a3661d5646a88d7910373144d5af7d82dd9f4d130aa0b772"
PACKAGE = "com.mh4g.gearui"
BASE_PACKAGE = "com.mh4u.native"
VERSION_CODE = 36
ELF = "lib/arm64-v8a/libmain.so"

OLD_TITLES = "1220 2301 9102 1a02 9002 1203 4d02 0103 1a02 8f02 1214 4d02 0104"


def patch_official_dex(data):
    dex = bytearray(patch_dump_prepare(data, 0x23F82))
    # SaveFolder's JPN titles and extdata, then SaveActivity's region check and
    # enumeration. The file layout matches Gear, with distinct DEX ID indices.
    changes = (
        (0x3AEFC, "0000", "0300"),
        (0x3AF08, OLD_TITLES,
         "1a00 9002 1a01 8f02 1a02 8e02 2430 9102 1002 0c01 1203 1214 1220"),
        (0x6DB8A, "0a", "08"),
        (0x3A240, "1a01 8f02 6e20 0309 1300 0a03 3803 0500 1a03 8002 2803 1a03 8102",
         "7110 4007 0300 0c03 0000 0000 0000 0000 0000 0000 0000 0000 0000"),
        (0x353B8, "3800 0c00", "3800 2000"),
        (0x3431C, OLD_TITLES,
         "6201 7f02 2110 1203 1214 0000 0000 0000 0000 0000 0000 0000 0000"),
        (0x34F80, "1222 2323 9102 1a04 9002 1205 4d04 0305 1a04 8f02 1216 4d04 0306 0154 0147 3524 7700",
         "1222 6203 7f02 1205 1216 1204 1207 0000 0000 0000 0000 0000 0000 0000 2138 3584 7700"),
        (0x3508A, "288a", "2889"),
    )
    for offset, before, after in changes:
        old, new = bytes.fromhex(before), bytes.fromhex(after)
        end = offset + len(old)
        if len(old) != len(new) or dex[offset:end] != old:
            raise ValueError(f"unexpected official save DEX at {offset:#x}")
        dex[offset:end] = new
    dex[12:32] = hashlib.sha1(dex[32:]).digest()
    struct.pack_into("<I", dex, 8, zlib.adler32(dex[12:]))
    return dex


def replace_text(path, before, after):
    text = path.read_text(encoding="utf-8")
    if before not in text:
        raise ValueError(f"missing {before!r} in {path.name}")
    path.write_text(text.replace(before, after), encoding="utf-8", newline="\n")


def rebuild_app(original, apktool, java):
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        stripped = work / "app.apk"
        with zipfile.ZipFile(stripped, "w") as archive:
            for name in original.namelist():
                if name in ("AndroidManifest.xml", "resources.arsc") or name.startswith("res/"):
                    archive.writestr(name, original.read(name))
            archive.writestr("classes.dex", patch_official_dex(original.read("classes.dex")))
        tool = [java, "-Xmx512m", "-jar", str(apktool.resolve())]
        decoded = work / "decoded"
        subprocess.run([*tool, "d", str(stripped), "-o", str(decoded)], check=True)
        replace_text(decoded / "AndroidManifest.xml", BASE_PACKAGE, PACKAGE)
        replace_text(decoded / "apktool.yml", "versionCode: 17", f"versionCode: {VERSION_CODE}")
        replace_text(decoded / "res/values/strings.xml", ">MH4U</string>", ">MH4G Gear</string>")
        smali = decoded / "smali"
        for path in (smali / "com/mh4u/port").glob("*.smali"):
            text = path.read_text(encoding="utf-8")
            if BASE_PACKAGE in text:
                replace_text(path, BASE_PACKAGE, PACKAGE)
        brand_smali(smali)
        rebuilt = work / "rebuilt.apk"
        subprocess.run([*tool, "b", str(decoded), "-o", str(rebuilt)], check=True)
        with zipfile.ZipFile(rebuilt) as archive:
            return {
                name: archive.read(name) for name in archive.namelist()
                if name in ("AndroidManifest.xml", "classes.dex", "resources.arsc") or name.startswith("res/")
            }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("official_apk", type=Path)
    parser.add_argument("unsigned_output", type=Path)
    parser.add_argument("--apktool", required=True, type=Path)
    parser.add_argument("--java", default="java")
    parser.add_argument("--llvm-bin", type=Path)
    parser.add_argument("--font", required=True, type=Path, help="pinned upstream Noto Sans SC variable font")
    parser.add_argument("--font-license", required=True, type=Path, help="OFL.txt for the upstream font")
    args = parser.parse_args()
    if hashlib.sha256(args.official_apk.read_bytes()).hexdigest() != OFFICIAL_APK_SHA256:
        parser.error("expected the official khorne-hub v1.0.2 Android APK")
    if sha256(args.font_license) != OFL_SHA256:
        parser.error("expected the accompanying Noto Sans SC OFL notice")
    with zipfile.ZipFile(args.official_apk) as original:
        replacements = {ELF: patch_official_host(original.read(ELF), args.llvm_bin, args.font)}
        replacements.update(rebuild_app(original, args.apktool, args.java))
        builder = patch_builder_zip(original.read(BUILDER_ASSET))
        replacements.update({BUILDER_ASSET: builder, "assets/code_library_id.txt": builder_library_id(builder)})
        with zipfile.ZipFile(args.unsigned_output, "x") as output:
            for entry in original.infolist():
                if entry.filename.startswith("res/"):
                    continue
                if entry.filename.startswith("META-INF/") and entry.filename.endswith((".RSA", ".SF", ".MF")):
                    continue
                contents = replacements.get(entry.filename)
                output.writestr(entry, contents if contents is not None else original.read(entry))
            # Aapt2 may rename resource files. Keep the rebuilt files with their resource table.
            for name, contents in replacements.items():
                if name.startswith("res/"):
                    output.writestr(name, contents)
            output.writestr("assets/licenses/MH4G-Menu-Font-OFL.txt", args.font_license.read_bytes())


if __name__ == "__main__":
    main()

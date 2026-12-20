"""Build a data-only mod for the existing Android ZIP importer, without the game or APK."""
from pathlib import Path
from zipfile import ZipFile, ZipInfo
import argparse


def package(output):
    data = Path(__file__).with_name("wardrobe.menu").read_bytes().replace(b"\r\n", b"\n")
    if len(data) > 1024 or not data.startswith(b"GearWardrobe/1 "):
        raise ValueError("Invalid menu format")
    with ZipFile(output, "x") as archive:
        archive.writestr(ZipInfo("romfs/gear/wardrobe.menu"), data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path, nargs="?", default=Path("GearWardrobe.zip"))
    package(parser.parse_args().output)

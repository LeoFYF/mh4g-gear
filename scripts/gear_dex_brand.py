"""Adapt the pinned Gear app's player-facing strings after baksmali disassembly."""
import re
from pathlib import Path

from gear_save_roots import patch_save_roots
from gear_quest_regions import patch_quest_regions
from gear_zh_ui import patch_chinese_ui


# Only the values of string constants. Java/JNI names, references and smali
# instruction syntax must keep the package and interfaces of the base APK.
LITERAL = re.compile(r'(?m)^([ \t]*(?:const-string(?:/jumbo)? [^,\n]+, |\.field [^\n]*? = ))"((?:\\.|[^"\\\n])*)"')


def _label(value: str, component: str) -> str:
    if component == "Notices":
        if value.startswith((r"This copy isn\'t signed by khorne-hub", r"Esta copia no est\u00e1 firmada por khorne-hub")):
            label = "Adaptación no oficial" if value.startswith("Esta") else "Unofficial MH4G Gear adaptation"
            return value + rf"\n\n{label}: https://github.com/LeoFYF/mh4g-gear"
        return value
    if value.startswith(("Your game files aren", "This is Monster Hunter 4G (Japan).")):
        return "Choose the decrypted Japanese MH4G game and its matching v1.2 Chinese update (.cia). Disable code mods for this build."
    if value.startswith(("Tus archivos del juego no son", r"Esto es Monster Hunter 4G (Jap\u00f3n).")):
        return "Elige el juego MH4G japonés descifrado y su actualización v1.2 en chino (.cia). Desactiva los mods de código para esta versión."
    if value.startswith("That save is from the Japanese game"):
        return "This save and the selected game must be from the same region."
    if value.startswith(r"Esa partida es del juego japon\u00e9s"):
        return "La partida y el juego seleccionado deben ser de la misma región."
    if value.startswith(r"\u2022 The game and its 1.3.0 update, USA"):
        return (r"\u2022 The decrypted MH4G Japanese game and its v1.2 Chinese update (.cia). Any filenames.\n"
                r"\u2022 Build libmh4g_code_native.so once on this phone or with the PC builder.\n"
                r"\u2022 Keep the game, update and library together. Choose that folder.")
    if value.startswith(r"\u2022 El juego y la actualizaci\u00f3n 1.3.0"):
        return (r"\u2022 El juego MH4G japonés descifrado y su actualización v1.2 en chino (.cia). Los nombres pueden variar.\n"
                r"\u2022 Crea libmh4g_code_native.so una vez, en el teléfono o con la herramienta de PC.\n"
                r"\u2022 Guarda el juego, la actualización y la biblioteca juntos. Elige esa carpeta.")
    if value == "Code mods: none in the folder (the single-screen mod goes in mods/)":
        return "Code mods: none"
    if value.startswith(r"Mods de c\u00f3digo: ninguno en la carpeta"):
        return "Mods de código: ninguno"
    if component in {"GameFolderActivity", "BuilderActivity", "Dump"}:
        value = value.replace("1.3.0", "1.2")
    if component == "SaveActivity" and "/00126300/data/00000001" in value:
        value = value.replace("/00126300/data/00000001", "/0011d700/data/00000001")
    if component == "GameFolderActivity" and value == "     0004000000126300":
        value = "     000400000011D700"

    # The picker also accepts an existing *_native.so. idBeside derives the
    # sidecar from the actual filename, and writeLaunch records that path.
    return (value.replace("libmh4u_code_native", "libmh4g_code_native")
            .replace("mh4u-log.", "mh4g-log.")
            .replace("Monster Hunter 4 Ultimate", "Monster Hunter 4G")
            .replace("MH4U", "MH4G"))


def brand_smali(smali_root: Path) -> None:
    if not (smali_root / "com/mh4u/port/GameFolderActivity.smali").is_file():
        raise ValueError("expected the Gear smali directory containing com/mh4u/port")
    for path in smali_root.rglob("*.smali"):
        original = path.read_text(encoding="utf-8")
        def replace(match: re.Match) -> str:
            return match[1] + '"' + _label(match[2], path.stem) + '"'
        revised = LITERAL.sub(replace, original)
        if original != revised:
            path.write_text(revised, encoding="utf-8", newline="\n")
    port = smali_root / "com/mh4u/port"
    patch_library_compatibility(port / "GameFolderActivity.smali")
    patch_builder_service(port / "BuilderService.smali")
    patch_save_roots(smali_root)
    patch_quest_regions(smali_root)
    patch_chinese_ui(port, LITERAL)


def patch_library_compatibility(path: Path) -> None:
    """Accept the pre-hunting MH4G library after checking its embedded/sidecar IDs."""
    original = path.read_text(encoding="utf-8")
    start = original.index(".method private libraryVersionProblem(")
    end = original.index(".end method", start)
    method = original[start:end]
    compare = """    if-eqz v3, :cond_4

    return-object v2"""
    accepted = """    if-nez v3, :mh4g_library_ok

    const-string v3, "1f3ea6fffd40f394"

    invoke-virtual {v3, v1}, Ljava/lang/String;->equals(Ljava/lang/Object;)Z

    move-result v3

    if-eqz v3, :cond_4

    :mh4g_library_ok
    return-object v2"""
    if method.count(compare) != 1:
        raise ValueError("unexpected Gear code library compatibility check")
    path.write_text(original[:start] + method.replace(compare, accepted) + original[end:],
                    encoding="utf-8", newline="\n")


def patch_builder_service(path: Path) -> None:
    """Keep incremental inputs and cap the memory-heavy Clang workers."""
    smali = path.read_text(encoding="utf-8")
    clean = """    const-string p2, "--clean"

    invoke-interface {v4, p2}, Ljava/util/List;->add(Ljava/lang/Object;)Z

"""
    if smali.count(clean) != 1:
        raise ValueError("unexpected Gear builder cleanup argument")
    smali = smali.replace(clean, "")
    start = smali.index(".method jobs()I")
    end = smali.index(".end method", start)
    body = smali[start:end]
    jobs = "    long-to-int v3, v3\n"
    limit = """    const/4 v4, 0x4

    invoke-static {v3, v4}, Ljava/lang/Math;->min(II)I

    move-result v3
"""
    if body.count(jobs) != 1:
        raise ValueError("unexpected Gear compiler worker calculation")
    path.write_text(smali[:start] + body.replace(jobs, jobs + "\n" + limit) + smali[end:],
                    encoding="utf-8", newline="\n")

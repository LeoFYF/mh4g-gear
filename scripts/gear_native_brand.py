# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#FIX#保留新版上游宿主的作者署名
"""Apply the MH4G runtime names and messages to the pinned Android Gear binary."""
from __future__ import annotations

import hashlib
import re
import struct


GEAR_MAIN_SHA256 = "dde3d8b6c85f0bc95e97d64cdbf3859edd32c90aeb0df6cdf3161c0b4e0eed2c"

# The source APK's .rodata section. A shorter message is padded with spaces:
# Clang inlines some std::string lengths and copies even when the text is long.
# String and instruction offsets remain fixed throughout the ELF.
RODATA_START = 0x10C800
RODATA_END = RODATA_START + 0x32F77C

# Prefixes uniquely identify the relevant UI text in this version. Do not
# change third-party credits, the common chat protocol, environment names, the
# profile ZIP format, old settings filenames or JNI class names.
MESSAGES = {
    "At most once a day the app asks GitHub": "The app checks for updates each time it starts. When a newer version is available, you can choose to open its APK download.",
    "Como mucho una vez al día la app le pregunta a GitHub": "La app busca actualizaciones cada vez que se inicia. Si hay una versión nueva, puedes abrir la descarga de su APK.",
    "This is Monster Hunter 4G (Japan).": "This adaptation requires the Japanese MH4G base game and its matching 1.2 Chinese update.",
    "Esto es Monster Hunter 4G (Japón).": "Esta adaptación requiere el juego base japonés MH4G y su actualización china 1.2.",
    "This copy of the game has no hubs": "Online hubs are unavailable for Japanese MH4G.",
    "Esta copia del juego no tiene hubs": "Los hubs en línea no están disponibles para MH4G de Japón.",
    "Crossplay: these rooms": "MH4G uses the Japanese game and its matching update. Hub discovery is unavailable for this game.",
    "Juego cruzado: estas salas": "MH4G usa el juego japonés y su actualización correspondiente. La búsqueda de hubs no está disponible para este juego.",
    "Everyone needs the same region of the game": "Everyone needs the same region and game update. Keep the app open while playing together.",
    "Todos necesitan la misma región del juego": "Todos necesitan la misma región y actualización del juego. Deja la app abierta mientras juegan juntos.",
    "Adds a mod from its .zip:": "Import an MH4G file mod from a ZIP with a romfs folder, directly or under 000400000011D700. Use files for the Japanese game. The app copies the files from the ZIP.",
    "Agrega un mod desde su .zip:": "Importa un mod de archivos de MH4G desde un ZIP con una carpeta romfs, directamente o en 000400000011D700. Usa archivos para el juego japonés. La app los copia desde el ZIP.",
    "Adds a mod from its folder, unpacked:": "Import an unpacked MH4G file mod. Choose the romfs folder's parent or the folder holding 000400000011D700. The app copies it.",
    "Agrega un mod desde su carpeta,": "Importa un mod de archivos de MH4G. Elige la carpeta que contiene romfs o 000400000011D700. La app copia los archivos.",
    "the game and its 1.3.0 update, USA,": "MH4G JPN and the MH4G 1.2 Chinese update, both decrypted.",
    "el juego y su actualización 1.3.0,": "MH4G de Japón y la actualización china 1.2, ambos descifrados.",
    "The 1.3.0 update (.cia, decrypted) is missing": "The MH4G 1.2 Chinese update (.cia, decrypted) is missing from the game folder.",
    "Falta la actualización 1.3.0 (.cia, descifrada)": "Falta la actualización china de MH4G 1.2 (.cia, descifrada) en la carpeta del juego.",
    "Ideas from jM5557's MH4U QOL": "Inspired by jM5557's MH4U QOL mods. Availability depends on the MH4G code library.",
    "Ideas de los mods MH4U QOL": "Inspirado en los mods MH4U QOL de jM5557. La disponibilidad depende de la librería de código de MH4G.",
}


def _brand_text(text: str) -> str:
    for prefix, replacement in MESSAGES.items():
        if text.startswith(prefix):
            return replacement
    # Library paths also occur inside long translated error messages.
    text = text.replace("mh4u_code", "mh4g_code")
    text = text.replace("0004000000126300", "000400000011D700") if "mod" in text.lower() else text
    text = text.replace("MH4U USA 1.3.0", "MH4G JPN 1.2").replace("MH4U de EE. UU. 1.3.0", "MH4G de Japón 1.2")
    if text.startswith("%s is not Monster Hunter 4 Ultimate") or text.startswith("%s no es Monster Hunter 4 Ultimate"):
        return text.replace("Monster Hunter 4 Ultimate", "Monster Hunter 4G")
    if text == "MH4U hub key:" or text.startswith("# MH4U for Android: the port's options"):
        return text  # hash salt and first-run ownership check for existing settings
    if text in ("MH4U for Android", "MH4U for Android 1.0.2", "MH4U for Android 1.0.2.5", " (MH4U)", "  (MH4U)") or text.startswith((
        "Everyone in the online chat, from both ports", "Todos los del chat en línea, de los dos ports"
    )):
        return text  # upstream credits and references to the original MH4U port
    text = text.replace("MH4U_profile_%", "MH4G_profile_%")
    text = re.sub(r"\bMH4U\b", "MH4G", text)
    return text.replace("mh4u-game", "mh4g-game").replace("mh4u-vsync", "mh4g-vsync").replace("mh4u-place", "mh4g-place")


def patch_runtime_messages(result: bytearray, rodata_start: int, rodata_end: int) -> None:
    rodata = result[rodata_start:rodata_end]
    for match in re.finditer(rb"[^\0]+", rodata):
        raw = match[0]
        if not (raw.startswith((b"At most once a day the app asks GitHub", b"Como mucho una vez al d"))
                or any(token in raw for token in (b"MH4U", b"mh4u", b"Monster Hunter", b"MH4G", b"1.3.0",
                                                  b"0004000000126300", b"Everyone needs the same region",
                                                  b"Todos necesitan la misma regi"))):
            continue
        try:
            value = raw.decode("utf-8")
        except UnicodeDecodeError:
            continue
        branded = _brand_text(value).encode("utf-8")
        if branded == raw:
            continue
        if len(branded) > len(raw):
            raise ValueError(f"Gear message exceeds its slot: {value[:70]}")
        start = rodata_start + match.start()
        result[start:start+len(raw)] = branded.ljust(len(raw), b" ")


def patch_gear_native(data: bytes) -> bytes:
    """Return a patched libmain.so. The JNI exports and ELF loader tables stay byte-identical."""
    if hashlib.sha256(data).hexdigest() != GEAR_MAIN_SHA256:
        raise ValueError("unsupported Gear libmain.so")
    result = bytearray(data)
    patch_runtime_messages(result, RODATA_START, RODATA_END)

    # Verify Files, app_native/verify_files.cpp. Compare title IDs before the
    # Japanese note so a valid mixed-region pair still reaches the mismatch
    # error. w9 and w8 are the two usable-Japanese predicates set immediately
    # above. Validity of both files gates the original mismatch path.
    _code(result, 0x662D54,
          "37000269 35000248 b94133e8 0a180108 7100051f 54001581 6b1c02df 54001540",
          "6b1c02df 54000081 35000228 37000209 140000ad b94133e8 6a18011f 54001540")
    # The same pair of language strings / same member signature, Report::info
    # in place of Report::problem for the supported Japanese region.
    _code(result, 0x662E88, "940021a3", "94002485")
    # Report the save for the detected valid title. The old ternary produced
    # the USA path whenever the game wasn't European. Keep the USA fallback
    # for a missing or unreadable base. Both save and extdata use this result.
    _code(result, 0x663914, "1a9f17e8", "52800028")  # mov w8, #1, tst w10,w8 below
    _code(result, 0x663924, "1a891173", "1a8912d3")  # csel w19,w22,w9,ne

    # Clang emits these short names as MOV immediates instead of referring
    # to .rodata. A seven-byte room prefix has two overlapping four-byte
    # stores, so both copies of its fourth letter must agree.
    _immediate(result, 0x57ED90, 0x7534, 0x6734)  # diagnostic thread: mh4g-vsync
    _immediate(result, 0x58FC38, 0x5534, 0x4734)  # empty host name: MH4G
    for tail, head in ((0x59072C, 0x590754), (0x62AF68, 0x62AF80), (0x969C64, 0x969C7C)):
        _immediate(result, tail, 0x2055, 0x2047)  # "G - "
        _immediate(result, head, 0x5534, 0x4734)  # "MH4G"
    return bytes(result)


def _code(data: bytearray, offset: int, original: str, replacement: str) -> None:
    before = b"".join(struct.pack("<I", int(word, 16)) for word in original.split())
    after = b"".join(struct.pack("<I", int(word, 16)) for word in replacement.split())
    if len(before) != len(after) or data[offset:offset+len(before)] != before:
        raise ValueError(f"unexpected Gear verifier instruction at {offset:#x}")
    data[offset:offset+len(before)] = after


def _immediate(data: bytearray, offset: int, original: int, replacement: int) -> None:
    instruction, = struct.unpack_from("<I", data, offset)
    if instruction & 0x1F800000 != 0x12800000 or (instruction >> 5) & 0xFFFF != original:
        raise ValueError(f"unexpected Gear literal instruction at {offset:#x}")
    struct.pack_into("<I", data, offset, (instruction & ~(0xFFFF << 5)) | (replacement << 5))

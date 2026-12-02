"""Exercise the Gear ARM64 single-screen adapters directly from an APK or libmain.so.

Install the optional test dependency with `python -m pip install unicorn==2.1.4`,
then run `python scripts/verify_gear_jpn_menu.py path/to/MH4G-Gear.apk`.
The test runs the shipped instructions at a nonzero load address. It models the
guest context and intercepts calls to external APIs. No game dump is required.
The call sites are specific to the Gear 1.0.2 host used by the MH4G build.
"""
import argparse
import hashlib
import struct
import zipfile
from itertools import product
from pathlib import Path

try:
    import unicorn as uc
    from unicorn import arm64_const
except ImportError:
    uc = None


BASE = 0x50000000
STACK, CTX, GUEST = 0x51010000, 0x51020000, 0x51030000
RETURN, ORIGINAL, REGISTER = 0x51050000, 0x51050004, 0x51050008
JPN, USA, EUR = 0x000400000011D700, 0x0004000000126300, 0x0004000000126100
JPN_CRC = 0xABC3B6DB
FRAME_PC, OBJECT_PC, CAMERA_PC = 0xADE220, 0xACF458, 0xBE2F70
GEAR_FRAME, GEAR_OBJECT, GEAR_CAMERA = 0x8C9CC4, 0x8D13D0, 0x8D06EC
HUNT_HOOKS = ((0xC2B2D0, 0x8CD574), (0x645664, 0x8D126C), (0x67E264, 0x8CE23C),
              (0x3A4270, 0x8D2070), (0x2CE3C8, 0x8D2070))
GAME_CONTROL, SPLAYER = 0xF976B8, 0xF98F08
CONTROL, PLAYERS, HUNTER, WEAPON = (0x08000000 + 0x2000 * i for i in range(4))
SPRINT_WEAPON_STATE = BASE + 0xCAF604


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_host(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as apk:
            return apk.read("lib/arm64-v8a/libmain.so")
    return path.read_bytes()


class Host:
    def __init__(self, elf):
        require(len(elf) >= 64 and elf[:6] == b"\x7fELF\x02\x01" and
                struct.unpack_from("<HH", elf, 16) == (3, 183), "expected a little-endian AArch64 shared library")
        self.machine = uc.Uc(uc.UC_ARCH_ARM64, uc.UC_MODE_ARM)
        phoff, = struct.unpack_from("<Q", elf, 32)
        size, count = struct.unpack_from("<HH", elf, 54)
        require(size == 56 and phoff + size * count <= len(elf), "invalid ELF program headers")
        for i in range(count):
            kind, flags, offset, va, _, filesz, memsz, alignment = struct.unpack_from("<II6Q", elf, phoff + i * size)
            if kind != 1:
                continue
            require(flags in (4, 5, 6) and alignment >= 0x4000 and (offset-va) % alignment == 0 and
                    offset + filesz <= len(elf) and filesz <= memsz and va + memsz < STACK - BASE - 0x10000,
                    f"incompatible Gear load segment at {va:#x}")
            first, last = va & ~4095, (va + memsz + 4095) & ~4095
            perm = uc.UC_PROT_READ
            if flags & 1:
                perm |= uc.UC_PROT_EXEC
            if flags & 2:
                perm |= uc.UC_PROT_WRITE
            self.machine.mem_map(BASE + first, last - first, perm)
            self.machine.mem_write(BASE + va, elf[offset:offset+filesz])
        self.machine.mem_map(STACK - 0x10000, 0x60000)
        self.machine.mem_map(GUEST + 0xF97000, 0x3000)
        self.machine.mem_map(GUEST + 0xEBC000, 0x1000)
        self.machine.mem_map(GUEST + 0xF9F000, 0x1000)
        self.machine.mem_map(GUEST + 0x1037000, 0x1000)
        self.machine.mem_map(GUEST + 0x1063000, 0x2000)
        self.machine.mem_map(GUEST + 0x106C000, 0x1000)
        self.machine.mem_map(GUEST + CONTROL, 0x1E000)
        self.write(CTX + 0xF8, "Q", GUEST)
        self.write(BASE + 0xD5D5F8, "I", GAME_CONTROL)
        self.write(BASE + 0xD5D91C, "I", SPLAYER)
        self.write(BASE + 0xD5D940, "I", 0xE4E7B8)
        self.write(GUEST + GAME_CONTROL, "I", CONTROL)
        self.write(GUEST + SPLAYER, "I", PLAYERS)
        self.write(GUEST + PLAYERS + 0xA98, "I", HUNTER)
        self.write(GUEST + HUNTER, "I", 0xE4E7B8)
        self.write(GUEST + HUNTER + 0xE30, "I", WEAPON)
        self.set_reg("tpidr_el0", STACK)
        self.events = []
        self.title = JPN
        self.string_mode = "empty"
        self.draw_result = None
        self.item_calls = []
        self.host_ns = 1000000000
        self.game_seconds = 1
        self.party_agreed = False
        self.machine.hook_add(uc.UC_HOOK_CODE, self.on_code)

    def reg(self, name):
        return self.machine.reg_read(getattr(arm64_const, "UC_ARM64_REG_" + name.upper()))

    def set_reg(self, name, value):
        self.machine.reg_write(getattr(arm64_const, "UC_ARM64_REG_" + name.upper()), value)

    def write(self, address, fmt, *values):
        self.machine.mem_write(address, struct.pack("<" + fmt, *values))

    def read(self, address, fmt):
        return struct.unpack("<" + fmt, self.machine.mem_read(address, struct.calcsize(fmt)))[0]

    def run(self, entry, stop=RETURN, **registers):
        for i in range(31):
            self.set_reg(f"x{i}", 0x5A0000 + i)
        self.set_reg("sp", STACK)
        self.set_reg("x30", RETURN)
        for name, value in registers.items():
            self.set_reg(name, value)
        self.events.clear()
        self.machine.emu_start(BASE + entry, stop, count=1200)
        return list(self.events)

    def on_code(self, machine, address, size, data):
        image_pc = address - BASE
        if address == REGISTER:
            self.events.append(("registered", self.reg("w0"), self.reg("x1")-BASE))
            machine.emu_stop()
        elif image_pc in (0x8C4B74, 0x52BD68):
            self.events.append(("skip-registration" if image_pc == 0x8C4B74 else "keep-bottom",))
            machine.emu_stop()
        elif image_pc in (0xC5DDC0, 0xC5DCF0):
            self.events.append(("single" if image_pc == 0xC5DDC0 else "bottom", self.reg("w0")))
            machine.emu_stop()
        elif image_pc == 0xC5DDB0:
            self.set_reg("x0", self.title)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0x8D7F6C:
            require(self.reg("sp") % 16 == 0, "unaligned frame call")
            self.events.append(("frame", self.reg("x0"), self.reg("w1"), self.reg("w2")))
            result = self.reg("x8")
            machine.mem_write(result, bytes(24))
            if self.string_mode == "short":
                self.write(result, "B", 6 << 1)
            elif self.string_mode == "long":
                self.write(result, "QQ", 33, 28)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc in (0x8C72F4, 0xC0EFEC):
            self.events.append(("log" if image_pc == 0x8C72F4 else "destroy",))
            self.set_reg("pc", self.reg("x30"))
        elif image_pc in (0xC12120, 0xC1214C):  # the game's state mutex
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0xC0C2B4:  # steady_clock::now()
            self.set_reg("x0", self.host_ns)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0xC5E050:  # SDL_GetTicksNS()
            self.set_reg("x0", 1000000000)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0xC5F1F0:  # the stock touch controller
            self.set_reg("x0", 1)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0xC5E750:  # no built-in town shortcut in the fixture
            self.set_reg("w0", 0xFFFFFFFF)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0x8DAE1C:  # successful projection of the menu
            self.set_reg("x0", 1)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0x8D2400:  # sample guest item selector / guards
            target = self.reg("w1")
            self.item_calls.append((target, self.reg("x3")))
            self.set_reg("x0", {0xCE7890: 1, 0xB1AD4C: 7}.get(target, 0))
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0x8BFC60:  # the scheduler's guest SleepThread call
            ns = self.read(CTX, "I") | self.read(CTX + 4, "I") << 32
            self.events.append(("sleep", self.reg("w1"), self.read(CTX + 0x38, "I"), ns))
            self.host_ns += ns
            self.write(CTX, "II", 0, 0)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc in (0x8E4AA0, 0x8E6A48, 0x8DC8D4):  # invoked with the translated address table
            self.events.append(("aid", image_pc))
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0x8DC6B8:
            self.events.append(("projection", self.reg("w1"), self.reg("w2")))
            self.set_reg("pc", self.reg("x30"))
        elif address == REGISTER + 4:  # Platform::GameSeconds
            self.set_reg("d0", struct.unpack("<Q", struct.pack("<d", self.game_seconds))[0])
            self.set_reg("pc", self.reg("x30"))
        elif address in (REGISTER + 8, REGISTER + 12):
            if address == REGISTER + 8:
                self.events.append(("vote", self.reg("w1")))
            else:
                self.set_reg("x0", int(self.party_agreed))
            self.set_reg("pc", self.reg("x30"))
        elif image_pc == 0xC597D0:  # atomic exchange of pending turn
            swap = self.reg("x1")
            old = self.read(swap, "Q")
            self.write(swap, "Q", self.reg("x0"))
            self.set_reg("x0", old)
            self.set_reg("pc", self.reg("x30"))
        elif address == REGISTER + 16:  # Platform::SetRefreshRate
            hz = struct.unpack("<d", struct.pack("<Q", self.reg("d0")))[0]
            self.events.append(("refresh", hz))
            self.set_reg("pc", self.reg("x30"))
        elif address == ORIGINAL:
            self.events.append(("original", self.reg("x0")))
            if self.draw_result is not None:
                screen, constants = self.draw_result
                self.write(CTX, "II", 0x77, 0x88)  # guest clobbers its argument registers
                self.write(GUEST + 0x4000 + 0x1BC, "I", screen << 1)
                self.write(GUEST + 0x4000 + 0x83C, "I", constants)
            self.set_reg("pc", self.reg("x30"))
        elif image_pc in (0x8DAA04, 0x8DAD08):
            scissor = image_pc == 0x8DAA04
            args = [self.reg(f"w{i}") for i in range(1, 4 if scissor else 5)]
            self.events.append(("scissor" if scissor else "object", self.reg("x0"), *args))
            self.set_reg("pc", self.reg("x30"))

    def check_return(self):
        require(self.reg("pc") == RETURN and self.reg("sp") == STACK, "callback failed to return on its original stack")
        require(all(self.reg(f"x{i}") == 0x5A0000 + i for i in range(19, 30)), "callee-saved register changed")


def check_registration(host):
    callbacks = {}
    for title, crc in product((JPN, USA, EUR, 0), (JPN_CRC, 0)):
        host.write(CTX + 20, "IQ", crc, title)
        for pc, original in ((FRAME_PC, GEAR_FRAME), (OBJECT_PC, GEAR_OBJECT),
                             (CAMERA_PC, GEAR_CAMERA), (CAMERA_PC, GEAR_FRAME),
                             (FRAME_PC, GEAR_OBJECT), (0x100000, GEAR_FRAME), *HUNT_HOOKS):
            actual = host.run(0x8C4C20, x23=CTX, x1=BASE + original, w0=pc, x8=REGISTER)
            message = f"unexpected registration for title {title:016x}, CRC {crc:08x}, guest {pc:08x}: {actual}"
            if title != JPN:
                require(actual == [("registered", pc, original)], message)
            elif crc == JPN_CRC and (pc, original) == (CAMERA_PC, GEAR_CAMERA):
                require(actual == [("registered", pc, original)], message)
                callbacks[pc] = original
            elif crc == JPN_CRC and (pc, original) in HUNT_HOOKS:
                require(len(actual) == 1 and actual[0][:2] == ("registered", pc), message)
                callbacks[pc] = actual[0][2]
            elif crc == JPN_CRC and (pc, original) in ((FRAME_PC, GEAR_FRAME), (OBJECT_PC, GEAR_OBJECT)):
                require(len(actual) == 1 and actual[0][:2] == ("registered", pc) and actual[0][2] != original, message)
                callbacks[pc] = actual[0][2]
            else:
                require(actual == [("skip-registration",)] and host.reg("x28") == CTX, message)
    return callbacks


def check_settings(host):
    for title in (JPN, USA, EUR, 0):
        host.title = title
        single = title in (JPN, USA)
        for pc in (0x52BCF0, 0x52BD48, 0x5F6D28):
            if pc == 0x52BD48:
                expected = ("bottom", 0) if single else ("keep-bottom",)
            else:
                expected = ("single", int(single))
            require(host.run(pc) == [expected], f"settings call at {pc:#x} rejected title {title:016x}")


def check_callbacks(host, callbacks):
    for option, mode in product((0, 1, 0), ("empty", "short", "long")):
        host.string_mode = mode
        host.write(BASE + 0xCAF35F, "B", option)
        expected = [("frame", CTX, option, 0)]
        if mode != "empty":
            expected.append(("log",))
        expected.extend([("destroy",), ("original", CTX)])
        actual = host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
        require(actual == expected, f"frame callback (option={option}, string={mode}): {actual}")
        host.check_return()

    for screen, constants in product((0, 7), (0, 0x7E00)):
        host.draw_result = (screen, constants)
        host.write(CTX, "II", 0x3130, 0x4000)
        host.write(GUEST + 0x41BC, "I", 0)
        host.write(GUEST + 0x483C, "I", 0)
        expected = [("original", CTX), ("scissor", CTX, 0x3130, 0x4000, screen)]
        if constants:
            expected.append(("object", CTX, 0x3130, 0x4000, constants, screen))
        actual = host.run(callbacks[OBJECT_PC], x0=CTX, x1=ORIGINAL)
        require(actual == expected, f"object callback (screen={screen}, constants={constants:#x}): {actual}")
        host.check_return()

    host.draw_result = None


def check_controls(host, callbacks):
    for mode, state, vtable, blocked in ((1, 0, 0xE4E7B8, 0), (1, 1, 0xE4E7B8, 1),
                                         (1, 2, 0xE4E7B8, 1), (1, 0, 0, 1),
                                         (2, 0, 0, 0), (5, 0, 0, 1)):
        host.write(GUEST + CONTROL + 0x2B, "B", mode)
        host.write(GUEST + HUNTER, "I", vtable)
        host.write(GUEST + WEAPON + 0x6F9, "B", state)
        host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
        host.check_return()
        require(host.read(SPRINT_WEAPON_STATE, "I") == blocked, f"automatic sprint gate: mode {mode}, state {state}")

    host.write(BASE + 0xD5E050, "I", 0x01037EA0)
    host.write(BASE + 0xD5DD78, "d", 12.0)
    host.write(BASE + 0xD5DD70, "d", 6.0)
    camera = WEAPON
    host.write(CTX, "II", camera, camera + 0xE80)
    host.write(GUEST + camera + 0xE88, "II", 0, 4000)
    host.write(GUEST + camera + 0xEC0, "IIII", 0, 4000, 0, 4000)
    actual = host.run(callbacks[CAMERA_PC], x0=CTX, x1=ORIGINAL)
    host.check_return()
    require(actual == [("original", CTX)], f"camera did not call its original: {actual}")
    expected = ((0xE88, 1092), (0xE8C, 1816), (0xEC0, 1092), (0xEC4, 1816), (0xEC8, 1092), (0xECC, 1816))
    for field, angle in expected:
        require(host.read(GUEST + camera + field, "I") == angle, f"incorrect swipe angle at {field:#x}")
    require(host.read(BASE + 0xD5DD80, "Q") == 1000000000, "camera hook did not publish activity to touch")


def check_touch_menus(host, callbacks):
    state = BASE + 0xCAF5F0
    item_info = CONTROL + 0x16000
    host.write(GUEST + GAME_CONTROL, "I", CONTROL)
    host.write(GUEST + CONTROL + 0x2B, "B", 1)
    host.write(GUEST + HUNTER, "I", 0xE4E7B8)
    host.write(GUEST + HUNTER + 0xA29C, "I", item_info)
    host.write(GUEST + 0xF9FB1C, "I", PLAYERS)
    host.write(GUEST + 0x106317C, "B", 2)
    host.write(GUEST + WEAPON + 0x6F9, "B", 0)
    host.write(GUEST + 0x3130, "I", 0x1833E2C8)
    host.draw_result = (0, 0x7E00)
    host.write(CTX, "II", 0x3130, 0x4000)
    host.run(callbacks[OBJECT_PC], x0=CTX, x1=ORIGINAL)
    host.draw_result = None
    host.write(BASE + 0xD5DF48, "i", 1)
    host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
    require(host.read(state + 36, "i") == 1, "rendered item bar did not enable the swipe strip")
    require(host.read(GUEST + item_info + 0x584, "H") == 7 and host.read(GUEST + item_info + 0x589, "B") == 2,
            "swipe did not change the highlighted item")
    require(host.read(BASE + 0xD5DF48, "i") == 0 and host.item_calls[-1] == (0xB1AD4C, 3), "item step dispatch")
    host.write(GUEST + 0x106317C, "B", 4)
    host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
    require(host.read(state + 8, "i") == 1 and host.read(state + 36, "i") == 0, "quest menu overrides the item bar")
    host.write(GUEST + 0x106317C, "B", 2)
    host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
    require(host.read(state + 8, "i") == 0, "closing the quest menu restores hunting controls")

    # A quest-board row at touch coordinates 120,90, rendered at 82.6,86.2 on the top.
    host.write(GUEST + CONTROL + 0x2B, "B", 2)
    host.write(GUEST + 0x3130, "I", 0x3138BB2E)
    host.write(CTX + 0x220, "fff", .6, -93.4, -15.8)
    host.run(0x8DAE18, x0=CTX, w1=0x3130, w2=0x4000, x3=CTX + 0x220)
    host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
    require(host.read(state + 8, "i") == 1, "visible quest board did not enable the menu pad")
    host.write(BASE + 0xCB5B50, "B", 1)
    host.write(BASE + 0xCB5C10, "ffff", 0, 0, 400, 240)
    finger = BASE + 0xCB0FD0
    host.write(finger, "Qiii4f", 13, 3, -1, 0, 82.8, 86.4, 82.8, 86.4)
    host.write(finger + 40, "Q", 950000000)
    host.write(CTX + 0x200, "IIQQQ", 0x701, 0, 0, 0, 13)
    host.run(0x5454B0, x0=CTX + 0x200)
    host.run(0x535860, BASE + 0x535864, x0=CTX + 0x300, x1=CTX + 0x304)
    require(host.reg("w0") == 1 and host.read(CTX + 0x300, "i") == 120 and
            host.read(CTX + 0x304, "i") == 90, "upper-screen tap was not transformed to its lower-screen row")
    host.write(finger + 56, "B", 1)
    host.run(0x5454B0, x0=CTX + 0x200)
    host.run(0x535860, BASE + 0x535864, x0=CTX + 0x300, x1=CTX + 0x304)
    require(host.reg("w0") == 0xFFFFFFFF, "a menu swipe became a stylus tap")


def check_navigation_scenes(host, callbacks):
    state = BASE + 0xCAF5F0
    areas, area, lobby = 0x08020000, 0x08025000, 0x08026000
    host.machine.mem_map(GUEST + areas, 0x20000)
    host.write(GUEST + 0x1037C18, "I", areas)
    host.write(GUEST + areas + 0x3818, "I", 1)
    host.write(GUEST + areas + 0x3820, "I", area)
    host.write(GUEST + 0xEBC240, "I", lobby)
    host.write(GUEST + lobby, "I", 0xE4AFF0)
    host.write(GUEST + area, "I", 0xE4BC1C)
    host.write(GUEST + CONTROL + 0x2B, "B", 2)
    host.write(GUEST + lobby + 0x172D5, "B", 2)
    host.write(GUEST + 0x1037BFC, "I", 42)
    host.write(BASE + 0xCAF35F, "B", 0)  # navigation does not require single-screen mode

    def frame(menu, label):
        host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
        require(host.read(state + 8, "i") == menu, label)

    def show(hash_value, screen, visible=True):
        host.write(CTX, "II", 0x3130, 0x4000)
        host.write(GUEST + 0x3130, "I", hash_value)
        host.write(GUEST + 0x3174, "I", 0x400 if visible else 0)
        host.draw_result = (screen, 0x7E00)
        host.run(callbacks[OBJECT_PC], x0=CTX, x1=ORIGINAL)
        host.draw_result = None

    frame(0, "ordinary town movement must not show the menu pad")
    require(host.read(state + 4, "i") == 2 and host.read(state + 76, "I") == 42, "town panel and frame")
    host.write(GUEST + lobby + 0x225, "B", 1)
    frame(1, "a fresh town interaction takes the direction keys")
    host.write(GUEST + lobby + 0x172D5, "B", 8)
    frame(1, "the gestures panel takes the direction keys")
    host.write(GUEST + lobby + 0x172D5, "B", 2)
    frame(0, "the stale busy byte after gestures must not keep the menu pad")
    for hash_value, label in ((0xDDCEF529, "equipment box"), (0x8696A9F5, "box actions"),
                              (0x1D91C604, "equipment sets"), (0xA98B3F04, "quest counter"),
                              (0x351037A0, "quest counter choices"), (0x3138BB2E, "quest board")):
        for screen in (0, 7):
            show(hash_value, screen)
            frame(1, f"{label} on screen {screen} must show the menu pad")
            frame(0, f"closing {label} releases the direction keys")
        show(hash_value, 7, visible=False)
        frame(0, f"hidden {label} must not show a menu pad")
    host.write(GUEST + area, "I", 0xE44B68)
    frame(1, "Arena equipment screen needs direction keys")
    require(host.read(state + 12, "i") == 0, "Arena equipment is not the front end")
    host.write(GUEST + area, "I", 0xE4BBAC)
    frame(1, "loading must hold the previous menu controls")
    host.write(GUEST + area, "I", 0xE45074)
    host.write(GUEST + CONTROL + 0x2B, "B", 1)
    for hud, menu in ((2, 0), (9, 1), (10, 1), (12, 1), (2, 0)):
        host.write(GUEST + 0x106317C, "B", hud)
        frame(menu, f"hunt HUD state {hud}")
    host.write(GUEST + area + 0x48, "I", 3)
    frame(1, "reward selection uses the menu pad")


def check_hunting_aids(host, callbacks):
    render = CONTROL + 0x9000
    host.write(GUEST + 0x1037C38, "I", render)
    host.write(GUEST + render + 0x6BA8, "I", 0x304441)
    host.write(BASE + 0xCAF28C, "BBB", 0, 0, 0)
    host.run(callbacks[FRAME_PC], x0=CTX, x1=ORIGINAL)
    require(host.read(GUEST + render + 0x6BA8, "I") == 1, "JP picture switches did not clear their own bits")
    host.write(CTX, "II", 0x3030, 0x5000)
    require(host.run(callbacks[0xC2B2D0], x0=CTX, x1=ORIGINAL) ==
            [("original", CTX), ("projection", 0x5000, 0x3030)], "JP damage projection")
    for pc, here, vtable in ((0x3A4270, 0xD5D634, 0xE4244C), (0x2CE3C8, 0xD5D6D4, 0xE41E44)):
        require(callbacks[pc] == 0x8D2070, "JP motion/multi blur routing")
        host.write(BASE + here, "I", vtable)
        host.write(BASE + here + 20, "I", 2)
        host.write(CTX, "I", CONTROL)
        host.write(GUEST + CONTROL, "I", vtable)
        host.write(BASE + 0xCAF34C, "I", 0)
        require(host.run(callbacks[pc], x0=CTX, x1=ORIGINAL) == [("original", CTX)],
                "enabled blur must render")
        host.write(BASE + 0xCAF34C, "I", 2)
        host.write(CTX + 0x110, "I", 0x5000)
        require(host.run(callbacks[pc], x0=CTX, x1=ORIGINAL) == [] and
                host.read(CTX + 0x3C, "I") == 0x5000 and host.read(CTX + 0x110, "I") == 0,
                "disabled blur must return without rendering")

    for layout, offset in ((0x01037EA0, 0xF232), (0x01057534, 0xF236)):
        host.write(BASE + 0xD5E050, "I", layout)
        host.run(0x8E6584, BASE + 0x8E6588)
        require(host.reg("w12") == offset and host.reg("x16") == 0x5A0010 and host.reg("x17") == 0x5A0011,
                "gather save offset or native scratch preservation")
    host.write(BASE + 0xD5E050, "I", 0x01037EA0)
    host.run(0x8E7B40, BASE + 0x8E7B44)
    require(host.reg("w10") == 0xDA18, "JP gather quest notification address")

    # The original QuestPlaying performs the actual write only after the room vote.
    host.write(BASE + 0xCAF258, "Q", CTX + 0x300)
    host.write(CTX + 0x300, "Q", CTX + 0x380)
    host.write(CTX + 0x380 + 0x38, "Q", REGISTER + 4)
    host.write(CTX + 0x380 + 0x90, "QQ", REGISTER + 8, REGISTER + 12)
    host.write(BASE + 0xCAF2A0, "If", 0x100, 1.0)
    host.write(GUEST + CONTROL + 0x8C, "I", 0x100)
    host.write(CTX, "I", CONTROL)
    host.run(callbacks[0x67E264], x0=CTX, x1=ORIGINAL)
    host.write(CTX, "II", PLAYERS, HUNTER)
    host.write(GUEST + HUNTER + 0x24, "B", 1)
    host.write(GUEST + PLAYERS + 0x3C, "I", 100)
    host.write(GUEST + PLAYERS + 0x48, "I", 0)
    run_wait = lambda: host.run(callbacks[0x645664], x0=CTX, x1=ORIGINAL)
    run_wait()
    host.game_seconds += .5
    run_wait()
    require(host.read(GUEST + PLAYERS + 0x3C, "I") == 100, "skip acted before the hold")
    host.game_seconds += .5
    require(("vote", 1) in run_wait(), "skip did not vote after the configured hold")
    require(host.read(GUEST + PLAYERS + 0x3C, "I") == 100, "skip bypassed the party vote")
    # The stock success path logs, so stop it after the verified store.
    host.party_agreed = True
    host.run(callbacks[0x645664], BASE + 0x8D1324, x0=CTX, x1=ORIGINAL)
    require(host.read(GUEST + PLAYERS + 0x3C, "I") == 0, "agreed skip did not cut the wait")



def check_pacing(elf):
    for entries in (3, 8):
        host = Host(elf)
        host.write(CTX + 20, "IQ", JPN_CRC, JPN)
        host.write(CTX + 0x30, "I", entries)
        installed, = host.run(0x8C4C20, x23=CTX, x1=BASE + GEAR_FRAME, w0=FRAME_PC, x8=REGISTER)
        require(installed[:2] == ("registered", FRAME_PC), f"couldn't install {entries}-entry frame")
        frame = installed[2]
        # Resolve the small subset of Gear's GOT used by the real timing
        # callback. External time and the scheduler's sleep are simulated.
        for slot, target in ((0xCA4A00, 0xCB09F0), (0xCA4A08, 0xCB09C8),
                             (0xCA5380, 0xD5DDA8), (0xCA4C28, 0xCBEF90), (0xCA4C20, 0xCBEF8C)):
            host.write(BASE + slot, "Q", BASE + target)
        host.write(BASE + 0xCB09F0, "B", 1)
        host.write(BASE + 0xCA4EA0, "Q", BASE + 0xCC07F0)
        host.write(BASE + 0xCAF258, "Q", CTX + 0x300)
        host.write(CTX + 0x300, "Q", CTX + 0x380)
        host.write(CTX + 0x380 + 0x28, "Q", REGISTER + 16)
        host.write(BASE + 0xCAF264, "BBB", 1, 0, 0)  # vblank, limiter_sleep, steady
        host.write(BASE + 0xD5E228, "I", 0xF12214 if entries == 8 else 0xF32004)
        main = CONTROL + 0x14000
        host.write(GUEST + 0x1037BBC, "I", main)

        period = 16666667
        host.write(BASE + 0xCBEF90, "Q", period)
        host.write(BASE + 0xD5DDA8, "Q", host.host_ns + period)
        host.write(BASE + 0xCAF260, "f", 60)
        host.write(GUEST + main + 0x30, "f", 60)

        def step():
            host.write(CTX, "II", main, 0x12345678)
            host.write(CTX + 0x110, "I", 0x23456789)
            events = host.run(frame, x0=CTX, x1=ORIGINAL)
            host.check_return()
            require(events.count(("original", CTX)) == 1, "pacing must run the guest frame once")
            require((host.read(CTX, "I"), host.read(CTX + 4, "I"), host.read(CTX + 0x110, "I")) ==
                    (main, 0x12345678, 0x23456789), "pacing did not preserve the guest registers")
            require(sum(e[0] == "aid" for e in events) == (3 if entries == 8 else 0),
                    "hunting callbacks must match the loaded library profile")
            return events

        first = step()
        require(not any(e[0] == "sleep" for e in first), "first frame must start promptly")
        require(host.read(BASE + 0xCBEF8C, "I") == 1 and host.read(GUEST + main + 0x30, "f") == 90,
                "60 FPS must use the VBlank grid and raise the guest limiter while pacing")
        host.host_ns += 5000000
        early = step()
        sleep = ("sleep", 0x10D934, 0x62D8C0, period - 5000000 + 150000)
        require(sleep in early and early.index(sleep) < early.index(("original", CTX)),
                f"early frame didn't sleep until VBlank: {early}")
        host.host_ns += period * 2
        require(not any(e[0] == "sleep" for e in step()), "late frame must run without an extra wait")

        host.write(BASE + 0xCAF260, "f", 30)
        require(not any(e[0] == "refresh" for e in step()) and host.read(BASE + 0xCBEF8C, "I") == 2 and
                host.read(GUEST + main + 0x30, "f") == 45, "30 FPS must use every second VBlank")

        host.write(BASE + 0xCAF260, "f", 0)
        host.write(GUEST + main + 0x30, "f", 60)
        step()
        step()
        require(host.read(GUEST + main + 0x30, "f") == 60, "the native cap must not compound every frame")

        host.write(BASE + 0xD5DDA8, "Q", 0)  # wait for the GSP to publish its next VBlank
        host.write(BASE + 0xCAF260, "f", 120)
        require(("refresh", 120) in step(), "a high frame cap must set the emulated refresh rate")
        require(("refresh", 120) not in step() and host.read(BASE + 0xCBEF8C, "I") == 0 and
                host.read(GUEST + main + 0x30, "f") == 120, "missing grid must fall back to the guest limiter")



def check_legacy_file_verification(elf):
    host = Host(elf)
    frame_pointer = STACK + 0x900
    value = frame_pointer - 0xD0
    identifiers = (b"1f3ea6fffd40f394", b"1f3ea6fffd40f395", b"")
    for long_id, identifier in product((False, True), identifiers):
        expected = BASE + 0x668644
        if identifier == b"1f3ea6fffd40f394":
            expected = BASE + (0x668634 if long_id else 0x6685B8)
        if long_id:
            host.write(value, "QQQ", 33, len(identifier), frame_pointer)
            host.machine.mem_write(frame_pointer, identifier + b"\0")
        else:
            host.machine.mem_write(value, bytes([len(identifier) << 1]) + identifier + b"\0")
        host.write(STACK + 0x300, "B", 7)
        host.run(0x668640, expected, x29=frame_pointer, w19=int(long_id))
        require(host.reg("pc") == expected and host.reg("sp") == STACK, "native legacy ID comparison")
        require(all(host.reg(f"x{i}") == 0x5A0000 + i for i in (16, 17)), "ID comparison changed scratch registers")
        if expected == BASE + 0x668644:
            require(host.reg("w8") == 7, "the original invalid ID path did not resume")


def check_lobby_panel(elf):
    host = Host(elf)
    pending, visible = BASE + 0xD75408, BASE + 0xD75409
    bottom_touch, bottom_pad = BASE + 0xCACD94, BASE + 0xCACD98
    placement_next = BASE + 0x8D8FDC
    pair, group = STACK + 0x160, CONTROL + 0x1000
    host.write(pair, "I", group)
    for mode, layout, block, shown in product((0, 1, 2, 3, 5), (0x01037EA0, 0x01057534),
                                               (40, 41, 42, 225, 226), (0, 0x400)):
        host.write(pending, "B", 0)
        host.write(BASE + 0xD5E050, "I", layout)
        host.write(GUEST + CONTROL + 0x2B, "B", mode)
        host.write(GUEST + group + 0x44, "I", shown)
        host.run(0x8D8FD8, placement_next, w8=block, x19=pair, x22=CTX, w27=9)
        targeted = bool(shown) and mode == 2 and layout == 0x01037EA0 and block == 41
        require(host.reg("w27") == (64 if targeted else 9), "lobby player list placement scope")
        require(host.read(pending, "B") == targeted and host.read(visible, "B") == 0,
                "lobby roster state must be published after the whole layout pass")
        require(host.reg("x8") == BASE + 0xD5E000 and host.reg("sp") == STACK and
                host.reg("x16") == 0x5A0010 and host.reg("x17") == 0x5A0011,
                "lobby placement changed the original frame state")

    host.write(GUEST + GAME_CONTROL, "I", 0)
    host.write(BASE + 0xD5E050, "I", 0x01037EA0)
    host.run(0x8D8FD8, placement_next, w8=41, x19=pair, x22=CTX, w27=9)
    require(host.reg("w27") == 9, "lobby placement while the game is loading")

    def corner(mode, roster):
        host.write(STACK + 0x3E0, "I", mode)
        host.write(visible, "B", roster)
        host.run(0x52DE40, BASE + 0x52DE44)
        return host.reg("w0")

    for mode in (1, 2, 3):
        host.write(bottom_pad, "B", 1)
        require(corner(mode, 1) == 1, "a dedicated lower screen must remain visible")
    host.write(bottom_touch, "B", 0)
    require(corner(0, 0) == 1, "the normal corner follows the player's choice")
    require(corner(0, 1) == 0, "a visible corner must close on entering the roster")
    host.write(bottom_pad, "B", 1)
    require(corner(0, 1) == 1, "a manual toggle must reopen the corner in the roster")
    host.write(bottom_pad, "B", 0)
    require(corner(0, 0) == 1 and host.read(bottom_touch, "B") == 0,
            "leaving the roster restores both previous corner settings")


def check_credits(host):
    original = b" github.com/khorne-hub/4u-native"
    repository = b"https://github.com/LeoFYF/mh4g-gear"
    for call, suffix in (
        (0x5A92C0, b"\nMH4G Gear (unofficial): " + repository),
        (0x5ABD90, b" | Unofficial MH4G adaptation"),
    ):
        host.run(call, BASE + 0xC0F364, x0=CTX)
        require(host.reg("pc") == BASE + 0xC0F364 and host.reg("x0") == CTX,
                "credits append changes the destination string")
        require(host.machine.mem_read(host.reg("x1"), host.reg("x2")) == original + suffix,
                "credits must preserve the original link and identify the adaptation")
    for addr, text in ((0x112CAF, b"MH4U for Android 1.0.2"), (0x1B5A4A, b"MH4U for Android")):
        require(host.machine.mem_read(BASE + addr, len(text) + 1) == text + b"\0",
                "credits must retain the MH4U title")


def check_layout(host):
    # ui540_yajirushi shares the ui540_help placement only in the JP layout.
    # The second selector retains the US table except for the 16 JP guide rows.
    extra, help_group = 0x0202B801, 0xFA2EEEF5
    shared = BASE + 0x2A73DC
    for layout in (0x01037EA0, 0x01057534, 0x01057420, 0):
        japanese = layout == 0x01037EA0
        host.write(BASE + 0xD5E050, "I", layout)
        for group in (extra, help_group, 0x5ECDA63D, 0x654A24EE):
            stop = BASE + 0x8D85B0
            host.run(0x8D85AC, stop, w9=group, x17=shared)
            require(host.reg("pc") == stop and host.reg("x10") == shared and
                    host.reg("w9") == (help_group if japanese and group == extra else group),
                    f"layout {layout:#x}: incorrect group lookup for {group:#x}")
        for index in (0, 49, 65, 304):
            stop = BASE + 0x8D8F4C
            host.run(0x8D8F48, stop, w12=index, w28=24, x3=shared)
            require(host.reg("pc") == stop, "placement selector failed to return")
            selected = host.reg("x12")
            expected_address = shared + 24 * index
            if not (japanese and index == 49):
                require(selected == expected_address, f"layout {layout:#x}: wrong table for {index}")
                continue
            require(selected != expected_address, "Japanese guide table is missing")
            expected = bytearray(host.machine.mem_read(expected_address, 16*24))
            for block, x, y in ((268, -86.7, -38.0), (270, -86.0, -39.4), (271, -87.4, -38.0)):
                offset = 24 * (block - 257)
                require(struct.unpack_from("<H", expected, offset)[0] == block, "unexpected source guide block")
                struct.pack_into("<3f", expected, offset + 12, x, x, y)
            require(host.machine.mem_read(selected, len(expected)) == expected, "incorrect Japanese guide placements")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("host", type=Path, help="Gear APK or extracted arm64-v8a/libmain.so")
    args = parser.parse_args()
    if uc is None:
        parser.exit(2, "Install the test dependency with: python -m pip install unicorn==2.1.4\n")
    try:
        elf = read_host(args.host)
        host = Host(elf)
        callbacks = check_registration(host)
        check_settings(host)
        check_callbacks(host, callbacks)
        check_controls(host, callbacks)
        check_touch_menus(host, callbacks)
        check_navigation_scenes(host, callbacks)
        check_hunting_aids(host, callbacks)
        check_layout(host)
        check_credits(host)
        check_pacing(elf)
        check_legacy_file_verification(elf)
        check_lobby_panel(elf)
    except (OSError, KeyError, ValueError, struct.error, zipfile.BadZipFile, uc.UcError) as exc:
        parser.exit(1, f"Gear single-screen verification failed: {exc}\n")
    print("Passed ARM64 hook registration, regional menus, sprint, camera, item swipe and projected quest touches.")
    print("Passed ARM64 Japanese hunting projection, picture switches, gather offsets and quest wait.")
    print("Passed stock Gear VBlank pacing with legacy and current hook profiles.")
    print("Passed Gathering Hall roster placement, manual corner toggle and other layouts.")
    print("Passed original MH4U attribution and the separate MH4G adaptation notice.")
    print("libmain.so SHA-256:", hashlib.sha256(elf).hexdigest())


if __name__ == "__main__":
    main()

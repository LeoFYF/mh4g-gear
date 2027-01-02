#!/usr/bin/env python3
# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#将新导入流程集成进 v36 安卓运行时
# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#FIX#接入顶点缓存宿主并修复导入闪退
"""Build an unsigned MH4G Gear upgrade from the verified v36 Android package.

Use the pinned 1.0.2.5 AArch64 renderer host and keep the existing phone builder.
Align the output with zipalign and sign it with the upgrade signing key.
"""
import argparse
import hashlib
import json
import re
import struct
import sys
import subprocess
import tempfile
import zipfile
from pathlib import Path

from gear_settings_android_zh import COMMON, SCREENS, localize

ROOT = Path(__file__).resolve().parents[1]
APK_VERSION_CODE = 80
RELEASE_NOTES = ROOT / "android/app/src/main/assets/gear-release-notes.json"
SOURCE_SHA256 = "70e037564206362e44884f5448546e2656c5808fd9391fdd13e709e86f6b2cbc"
PACKAGE = "Lcom/mh4u/port/"
ACTIVITY = "Landroid/app/Activity;"
CONTEXT = "Landroid/content/Context;"
INTENT = "Landroid/content/Intent;"
BUNDLE = "Landroid/os/Bundle;"
FILE = "Ljava/io/File;"
RUNNABLE = "Ljava/lang/Runnable;"
GAME = PACKAGE + "GameFolderActivity;"
GAME_IMPORTS = PACKAGE + "GameImports;"
CENTER = PACKAGE + "ImportCenter;"
SAVE_PARTS = PACKAGE + "SaveParts;"


def wire(text):
    pause = ".method protected onPause()V\n    .locals 0\n"
    if text.count(pause) != 1:
        raise ValueError("expected injected GameActivity.onPause")
    text = text.replace(pause, pause + "    invoke-static {}, Lcom/mh4u/port/AspectReminder;->stop()V\n    invoke-static {}, Lcom/mh4u/port/TouchDials;->stop()V\n    invoke-static {}, Lcom/mh4u/port/PadBridge;->release()V\n")
    for event, name in (("KeyEvent", "KeyEvent"), ("MotionEvent", "GenericMotionEvent")):
        sig = f"dispatch{name}(Landroid/view/{event};)Z"
        if sig in text:
            raise ValueError(f"GameActivity already dispatches {event}")
        text += f"""
.method public {sig}
    .locals 1
    invoke-static {{p0, p1}}, Lcom/mh4u/port/PadBridge;->dispatch(Landroid/content/Context;Landroid/view/{event};)Z
    move-result v0
    if-nez v0, :consumed
    invoke-super {{p0, p1}}, Lorg/libsdl/app/SDLActivity;->{sig}
    move-result v0
    :consumed
    return v0
.end method
"""
    text += """
.method public static editTouchDials()V
    .locals 0
    invoke-static {}, Lcom/mh4u/port/TouchDials;->edit()V
    return-void
.end method

.method public static toggleTouchDials()V
    .locals 0
    invoke-static {}, Lcom/mh4u/port/TouchDials;->toggle()V
    return-void
.end method
"""
    return text

def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"expected one occurrence of {old!r}, got {text.count(old)}")
    return text.replace(old, new, 1)


def replace_method(text, signature, instructions, locals_count=0):
    start = text.index(".method " + signature + "\n")
    end = text.index(".end method", start)
    return text[:start] + f".method {signature}\n    .locals {locals_count}\n{instructions}\n" + text[end:]


def in_method(text, name, operation):
    match = re.search(r"(?m)^\.method [^\n]*\b" + re.escape(name), text)
    if not match:
        raise ValueError(f"method not found: {name}")
    start = match.start()
    end = text.index(".end method", start)
    return text[:start] + operation(text[start:end]) + text[end:]


def add_after(text, marker, instructions):
    return once(text, marker, marker + "\n" + instructions)


REPORT_CLASSES = ("Diag", "LogShareActivity", "ShortcutActivity")


def patch_smali(decoded):
    directory = decoded / "smali/com/mh4u/port"

    def read(name):
        return (directory / (name + ".smali")).read_text(encoding="utf-8")

    def write(name, text):
        if name in ("SaveFolderActivity", "GameActivity"):
            text = once(text, f"{PACKAGE}SaveFolder;->applyPending({CONTEXT})Ljava/lang/String;",
                        f"{SAVE_PARTS}->launchFolder({CONTEXT})Ljava/lang/String;")
            text = once(text, f"{PACKAGE}SaveActivity;->applyPending({CONTEXT})[Ljava/lang/String;",
                        f"{SAVE_PARTS}->launchSave({CONTEXT})[Ljava/lang/String;")
            if name == "GameActivity":
                text = once(text, f"{PACKAGE}ExtraImportActivity;->applyPending({CONTEXT})V",
                            f"{SAVE_PARTS}->launchEvents({CONTEXT})V")
        (directory / (name + ".smali")).write_text(text, encoding="utf-8")

    name = "GameFolderActivity"
    text = read(name)
    text = once(text, "# instance fields", "# instance fields\n.field importBusy:Z")
    for field in ("buildFolder", "buildHere", "pick", "status", "change"):
        text = once(text, ".field private " + field + ":", ".field " + field + ":")
    for method in ("saved()", f"contents({FILE})", f"verify({FILE})", f"libraryVersionProblem({FILE})",
                   f"accept({FILE})", "hasAccess()"):
        text = once(text, ".method private " + method, ".method " + method)
        pattern = r"(?m)(invoke-direct)(/range)?( [^\n]*" + re.escape(GAME + "->" + method) + r")"
        text = re.sub(pattern, r"invoke-virtual\2\3", text)
    text = once(text, f".method private static looksLikeLibrary({FILE})Z", f".method static looksLikeLibrary({FILE})Z")
    text = once(text, f".method contents({FILE})[{FILE}", f".method private folderContents({FILE})[{FILE}")
    text += f"""
.method contents({FILE})[{FILE}
    .locals 1
    invoke-direct {{p0, p1}}, {GAME}->folderContents({FILE})[{FILE}
    move-result-object v0
    invoke-static {{p0, v0}}, {GAME_IMPORTS}->inputs({CONTEXT}[{FILE})[{FILE}
    move-result-object v0
    return-object v0
.end method
"""
    text = replace_method(text, "private look()V", f"""    invoke-static {{p0}}, {GAME_IMPORTS}->show({GAME})V
    return-void""")
    text = replace_method(text, f"private ready({FILE})Z", f"""    if-eqz p1, :not_ready
    invoke-virtual {{p0, p1}}, {GAME}->contents({FILE})[{FILE}
    move-result-object v0
    invoke-static {{p0, v0}}, {GAME_IMPORTS}->ready({GAME}[{FILE})Z
    move-result v0
    return v0
    :not_ready
    const/4 v0, 0x0
    return v0""", 1)
    text = replace_method(text, "private refreshButton()V", "    return-void")
    text = replace_method(text, "hasAccess()Z", f"""    invoke-static {{p0}}, {CENTER}->hasStorageAccess({CONTEXT})Z
    move-result v0
    return v0""", 1)
    text = in_method(text, "startGame()", lambda s: add_after(s, "    .locals 2",
        f"""    invoke-static {{p0}}, {GAME_IMPORTS}->canLaunch({GAME})Z
    move-result v0
    if-nez v0, :storage_granted
    return-void
    :storage_granted"""))
    text = in_method(text, "onResume()", lambda s: add_after(s,
        f"    invoke-super {{p0}}, {ACTIVITY}->onResume()V",
        f"    invoke-static {{p0}}, {GAME_IMPORTS}->resume({GAME})V"))
    text = in_method(text, "onRequestPermissionsResult(", lambda s: add_after(s, "    .locals 0",
        f"""    invoke-super {{p0, p1, p2, p3}}, {ACTIVITY}->onRequestPermissionsResult(I[Ljava/lang/String;[I)V
    invoke-static {{p0}}, {GAME_IMPORTS}->resume({GAME})V"""))
    text = in_method(text, "onActivityResult(", lambda s: add_after(s,
        f"    invoke-super {{p0, p1, p2, p3}}, {ACTIVITY}->onActivityResult(II{INTENT})V",
        f"""    invoke-static {{p0, p1, p2, p3}}, {GAME_IMPORTS}->result({GAME}II{INTENT})Z
    move-result v0
    if-eqz v0, :old_result
    return-void
    :old_result"""))
    def finished(method, reg, count):
        old = f"    invoke-virtual {{p0, {reg}}}, {GAME}->verify({FILE})V"
        if method.count(old) != count:
            raise ValueError("unexpected launcher builder-result path")
        return method.replace(old,
            f"    invoke-static {{p0, {reg}}}, {GAME_IMPORTS}->buildFinished({CONTEXT}{FILE})V\n"
            f"    invoke-direct {{p0}}, {GAME}->look()V", 1)
    text = in_method(text, "onActivityResult(", lambda s: finished(s, "p1", 2))
    text = in_method(text, "onResume()", lambda s: finished(s, "v0", 1))
    text = replace_method(text,
        f"private synthetic lambda$verify$8({FILE}Ljava/lang/String;{FILE})V",
        f"""    invoke-static {{p0, p3, p2}}, {GAME_IMPORTS}->finishVerification({GAME}{FILE}Ljava/lang/String;)V
    return-void""")
    text = in_method(text, "lambda$verify$9(", lambda s: add_after(s,
        f"""    invoke-virtual {{p0, p1}}, {GAME}->contents({FILE})[{FILE}

    move-result-object v0""",
        f"""    invoke-static {{p0, p1, v0}}, {GAME_IMPORTS}->checkLaunchInputs({GAME}{FILE}[{FILE})Z
    move-result v1
    if-nez v1, :inputs_valid
    return-void
    :inputs_valid"""))
    write(name, text)

    def cache_failure(method):
        insert = """
    const-string v0, "cache"
    invoke-virtual {v0, p0}, Ljava/lang/String;->equals(Ljava/lang/Object;)Z
    move-result v0
    if-eqz v0, :gear_original_failure
    const-string v0, "增量更新已暂停，未覆盖游戏库。请查看下方缓存诊断。"
    return-object v0
    :gear_original_failure
"""
        locals_line = re.search(r"(?m)^    \.locals ([1-9][0-9]*)$", method)
        if not locals_line:
            raise ValueError("unknown BuilderText failure method")
        return add_after(method, locals_line[0], insert)
    write("BuilderText", in_method(read("BuilderText"), "failure(", cache_failure))

    name = "BuilderActivity"
    text = in_method(read(name), "look()", lambda s: add_after(s, "    :cond_4",
        f"""    iget-object v1, p0, {PACKAGE}BuilderActivity;->game:{FILE}
    const/4 v2, 0x0
    invoke-static {{p0, v2, v1}}, {GAME_IMPORTS}->input({CONTEXT}I{FILE}){FILE}
    move-result-object v1
    iput-object v1, p0, {PACKAGE}BuilderActivity;->game:{FILE}
    iget-object v1, p0, {PACKAGE}BuilderActivity;->update:{FILE}
    const/4 v2, 0x1
    invoke-static {{p0, v2, v1}}, {GAME_IMPORTS}->input({CONTEXT}I{FILE}){FILE}
    move-result-object v1
    iput-object v1, p0, {PACKAGE}BuilderActivity;->update:{FILE}"""))
    text = replace_method(text, f"private static codeMods({FILE})Ljava/util/List;", f"""
    invoke-static {{p0}}, {PACKAGE}CodeVariants;->codeMods({FILE})Ljava/util/List;
    move-result-object v0
    return-object v0""", 1)
    write(name, text)

    name = "ImportActivity"
    owner = PACKAGE + name + ";"
    field = f"{owner}->center:{CENTER}"
    text = read(name)
    text = once(text, "# instance fields", f"# instance fields\n.field private center:{CENTER}")
    text = in_method(text, "onCreate(", lambda s: add_after(s, f"    iput v0, p0, {owner}->kind:I",
        f"""    if-eqz v0, :center
    const/4 v1, 0x3
    if-lt v0, v1, :original_picker
    :center
    new-instance v1, {CENTER}
    invoke-direct {{v1, p0, v0, p1}}, {CENTER}-><init>({owner}I{BUNDLE})V
    iput-object v1, p0, {field}
    return-void
    :original_picker"""))
    text = in_method(text, "onActivityResult(", lambda s: add_after(s,
        f"    invoke-super {{p0, p1, p2, p3}}, {ACTIVITY}->onActivityResult(II{INTENT})V",
        f"""    iget-object v0, p0, {field}
    if-eqz v0, :original_result
    invoke-virtual {{v0, p1, p2, p3}}, {CENTER}->result(II{INTENT})V
    return-void
    :original_result"""))
    text = in_method(text, "onBackPressed()", lambda s: add_after(s, "    .locals 1",
        f"""    iget-object v0, p0, {field}
    if-eqz v0, :original_back
    invoke-virtual {{v0}}, {CENTER}->back()Z
    move-result v0
    if-eqz v0, :original_back
    return-void
    :original_back"""))
    for method, params, invoke in (("onResume", "", "resume"), ("onSaveInstanceState", BUNDLE, "remember")):
        state = ", p1" if params else ""
        text += f"""
.method protected {method}({params})V
    .locals 1
    invoke-super {{p0{state}}}, {ACTIVITY}->{method}({params})V
    iget-object v0, p0, {field}
    if-eqz v0, :done
    invoke-virtual {{v0{state}}}, {CENTER}->{invoke}({params})V
    :done
    return-void
.end method
"""
    text += f"""
.method public onRequestPermissionsResult(I[Ljava/lang/String;[I)V
    .locals 1
    invoke-super {{p0, p1, p2, p3}}, {ACTIVITY}->onRequestPermissionsResult(I[Ljava/lang/String;[I)V
    iget-object v0, p0, {field}
    if-eqz v0, :done
    invoke-virtual {{v0, p1}}, {CENTER}->permissionResult(I)V
    :done
    return-void
.end method
"""
    text = once(text, "(?i)0004000[0e]00126[13]00", "(?i)0004000[0e]0011d700")
    text = in_method(text, "rank(", lambda s: s.replace("00126300", "0011D700"))
    write(name, text)

    name = "GameActivity"
    text = read(name)
    sdl_activity = "Lorg/libsdl/app/SDLActivity;"
    power_log = PACKAGE + "GearPowerLog;"
    updates = PACKAGE + "GearUpdates;"
    version = PACKAGE + "GearVersion;"
    text = in_method(text, "onResume()", lambda s: add_after(s,
        f"    invoke-direct {{p0}}, {PACKAGE}GameActivity;->pickRefreshRate()V",
        f"    invoke-static {{p0}}, {power_log}->start({ACTIVITY})V\n"
        f"    invoke-static {{p0}}, {updates}->resumeGame({ACTIVITY})V\n"
        f"    invoke-static {{p0}}, {GAME_IMPORTS}->showPaths({CONTEXT})V\n"
        f"    invoke-static {{p0}}, {PACKAGE}GearGX;->resumePanel({ACTIVITY})V\n"
        f"    invoke-static {{p0}}, {PACKAGE}AspectReminder;->start({ACTIVITY})V\n"
        f"    invoke-static {{p0}}, {PACKAGE}TouchDials;->start({ACTIVITY})V"))
    if ".method protected onPause()V" in text:
        raise ValueError("expected GameActivity to inherit onPause")
    text += f"""
.method protected onPause()V
    .locals 0
    invoke-static {{p0}}, {updates}->pauseGame({ACTIVITY})V
    invoke-static {{p0}}, {power_log}->stop({ACTIVITY})V
    invoke-super {{p0}}, {sdl_activity}->onPause()V
    return-void
.end method
"""
    for method, target in (("showSaveFolder", "GearPaths;->showSaves"),
                           ("showSaveImport", "GearPaths;->showSaves"),
                           ("showModImport", "GearGX;->addFromGame"),
                           ("showModFolderImport", "GearGX;->addFromGame")):
        text = replace_method(text, f"public static {method}()V",
                              f"    invoke-static {{}}, {PACKAGE}{target}()V\n    return-void")
    for method, target, mode in (
            ("showMainSavePath", "GearPaths;->pick", 0),
            ("showExtraSavePath", "GearPaths;->pick", 1),
            ("showTextureFolder", "GearPaths;->pick", 2),
            ("showLibraryBuild", "GameImports;->fromGame", 5),
            ("showBaseFile", "GameImports;->fromGame", 0),
            ("showUpdateFile", "GameImports;->fromGame", 1),
            ("showGameLibrary", "GameImports;->fromGame", 2),
            ("showStorageAccess", "GameImports;->fromGame", 3),
            ("showCheckFiles", "GameImports;->fromGame", 4)):
        text += f"""
.method public static {method}()V
    .locals 1
    const/4 v0, 0x{mode}
    invoke-static {{v0}}, {PACKAGE}{target}(I)V
    return-void
.end method
"""
    if " onActivityResult(" in text:
        raise ValueError("unexpected game document handler")
    for op, action in enumerate(("showModDetails","toggleGearMod","showModZip","showModFolder",
                                 "showModConflicts","showModOrder","showModRefresh")):
        text += f"""
.method public static {action}()V
    .locals 1
    const/4 v0, 0x{op}
    invoke-static {{v0}}, {PACKAGE}GearGX;->fromPanel(I)V
    return-void
.end method
"""
    text += f"""
.method public onActivityResult(II{INTENT})V
    .locals 1
    invoke-static {{p0,p1,p2,p3}}, {PACKAGE}GearGX;->result({ACTIVITY}II{INTENT})Z
    move-result v0
    if-nez v0, :handled
    invoke-super {{p0,p1,p2,p3}}, {sdl_activity}->onActivityResult(II{INTENT})V
    :handled
    return-void
.end method

.method public static showPadEditor()V
    .locals 0
    invoke-static {{}}, {PACKAGE}PadEditor;->show()V
    return-void
.end method

.method public static showOriginalQuests()V
    .locals 0
    invoke-static {{}}, {PACKAGE}GearPaths;->showOriginalQuests()V
    return-void
.end method

.method public static showGearMods()V
    .locals 0
    invoke-static {{}}, {PACKAGE}GearGX;->showFromGame()V
    return-void
.end method

.method public static showAddMod()V
    .locals 0
    invoke-static {{}}, {PACKAGE}GearGX;->addFromGame()V
    return-void
.end method

.method public static showNewCheat()V
    .locals 1
    const/4 v0, 0x5
    invoke-static {{v0}}, {CENTER}->openFromGame(I)V
    return-void
.end method

.method public static showCheatVariables()V
    .locals 0
    invoke-static {{}}, {CENTER}->openCheatVariables()V
    return-void
.end method

.method public static checkGearUpdates()V
    .locals 0
    invoke-static {{}}, {PACKAGE}GearUpdates;->checkFromGame()V
    return-void
.end method

.method public static checkGrayUpdates()V
    .locals 0
    invoke-static {{}}, {PACKAGE}GearUpdates;->grayFromGame()V
    return-void
.end method

.method public static showGearVersion()V
    .locals 1
    const/4 v0, 0x0
    invoke-static {{v0}}, {version}->showFromGame(Z)V
    return-void
.end method

.method public static showGearHistory()V
    .locals 1
    const/4 v0, 0x1
    invoke-static {{v0}}, {version}->showFromGame(Z)V
    return-void
.end method

.method public static enableGearTextures()V
    .locals 1
    const/4 v0, 0x1
    invoke-static {{v0}}, {CENTER}->setTexturesFromGame(Z)V
    return-void
.end method

.method public static disableGearTextures()V
    .locals 1
    const/4 v0, 0x0
    invoke-static {{v0}}, {CENTER}->setTexturesFromGame(Z)V
    return-void
.end method

.method public static showGearButton()V
    .locals 1
    const/4 v0, 0x0
    invoke-static {{v0}}, {PACKAGE}GearHud;->setSettingsButtonHiddenFromGame(Z)V
    return-void
.end method

.method public static hideGearButton()V
    .locals 1
    const/4 v0, 0x1
    invoke-static {{v0}}, {PACKAGE}GearHud;->setSettingsButtonHiddenFromGame(Z)V
    return-void
.end method
"""
    text = once(text, f"    invoke-static {{p0}}, {PACKAGE}ExtraImportActivity;->applyPending({CONTEXT})V",
                f"    invoke-static {{p0}}, {SAVE_PARTS}->configureRuntime({CONTEXT})V\n"
                f"    invoke-static {{p0}}, {GAME_IMPORTS}->fillAspectDefault({CONTEXT})V\n"
                f"    invoke-static {{p0}}, {CENTER}->configureTextures({CONTEXT})V\n"
                f"    invoke-static {{p0}}, {PACKAGE}GearHud;->configure({CONTEXT})V\n"
                f"    invoke-static {{p0}}, {PACKAGE}ExtraImportActivity;->applyPending({CONTEXT})V")
    text = wire(text)
    write(name, text)

    name = "Notices"
    text = read(name)
    text = replace_method(text, f"static updatesOn({CONTEXT})Z", f"""    invoke-static {{p0}}, {updates}->updatesOn({CONTEXT})Z
    move-result v0
    return v0""", 1)
    text = replace_method(text, f"static checkInBackground({CONTEXT})V", f"""    invoke-static {{p0}}, {updates}->check({CONTEXT})V
    return-void""")
    text = replace_method(text, f"private static updateThen({ACTIVITY}{RUNNABLE})V", f"""    invoke-static {{p0, p1}}, {updates}->beforeGame({ACTIVITY}{RUNNABLE})V
    return-void""")
    text = in_method(text, "beforeGame(", lambda s: add_after(s, "    .locals 7",
        f"""    invoke-static {{p0}}, {GAME_IMPORTS}->isSupportedMh4g({CONTEXT})Z
    move-result v0
    if-eqz v0, :upstream_signature_notice
    invoke-static {{p0, p1}}, {updates}->beforeGame({ACTIVITY}{RUNNABLE})V
    return-void
    :upstream_signature_notice"""))
    # Apktool retains the old compiler-generated classes. Stub their now-unused
    # bodies so the APK carries no updater URLs for the original project.
    text = replace_method(text, "static synthetic lambda$checkInBackground$0(Landroid/content/SharedPreferences;)V",
                          "    return-void")
    text = replace_method(text, f"static synthetic lambda$updateThen$2({ACTIVITY}{RUNNABLE})V",
                          "    return-void")
    write(name, text)

    name = "SaveFolder"
    text = replace_method(read(name), f"static extDir({FILE}Ljava/lang/String;){FILE}", f"""
    invoke-static {{p0, p1}}, {SAVE_PARTS}->extDir({FILE}Ljava/lang/String;){FILE}
    move-result-object v0
    return-object v0""", 1)
    write(name, text)

    name = "SaveFolderActivity"
    def prepare_save(method):
        old = "    invoke-interface/range {p1 .. p1}, Ljava/lang/Runnable;->run()V"
        if method.count(old) != 2:
            raise ValueError("unexpected save gate continuation")
        return method.replace(old, f"    invoke-static/range {{p0 .. p1}}, {SAVE_PARTS}->beforeGame({ACTIVITY}{RUNNABLE})V")
    text = in_method(read(name), "check(", prepare_save)
    text = in_method(text, "gate(", lambda s: once(s,
        f"    invoke-static {{p0, p1, v4}}, {PACKAGE}SaveFolderActivity;->check({ACTIVITY}{RUNNABLE}Z)V",
        f"    invoke-static {{p0, p1}}, {SAVE_PARTS}->beforeGame({ACTIVITY}{RUNNABLE})V"))
    write(name, text)

    name = "SaveActivity"
    uri = "Landroid/net/Uri;"
    resolver = "Landroid/content/ContentResolver;"
    string = "Ljava/lang/String;"
    text = read(name)
    for method, extra in (("saveDir", 0), ("extDir", 1)):
        text = replace_method(text, f"static {method}({CONTEXT}{string}){FILE}", f"""    const/4 v0, 0x{extra}
    invoke-static {{p0, p1, v0}}, {SAVE_PARTS}->live({CONTEXT}{string}Z){FILE}
    move-result-object v0
    return-object v0""", 1)
    text = once(text, f".method private static child({resolver}{uri}{string}Z){uri}",
                f".method static child({resolver}{uri}{string}Z){uri}")
    copy_call = f"{PACKAGE}SaveActivity;->copyOut({resolver}{FILE}{uri})V"
    main_export = f"    invoke-static {{v0, v9, v10}}, {copy_call}"
    def export_save(method):
        first = method.index(main_export)
        last = method.index("    :cond_3", first)
        method = method[:first] + f"    invoke-static {{v0, v9, v10}}, {SAVE_PARTS}->exportMain({resolver}{FILE}{uri})V\n\n" + method[last:]
        # Preserve the region id before extDir replaces v8 with the chosen directory.
        call_ext = f"    invoke-static {{p0, v8}}, {PACKAGE}SaveActivity;->extDir({CONTEXT}{string}){FILE}"
        method = once(method, call_ext, "    move-object v13, v8\n\n" + call_ext)
        return once(method, f"    invoke-static {{v0, v8, v9}}, {copy_call}",
                    f"    invoke-static {{v0, v8, v9, v13}}, {SAVE_PARTS}->exportExtra({resolver}{FILE}{uri}{string})V")
    text = in_method(text, "doExport(", export_save)
    write(name, text)

    name = "ExtraImportActivity"
    text = read(name)
    legacy = f"{PACKAGE}SaveFolder;->extDir({FILE}{string}){FILE}"
    current = f"{PACKAGE}SaveActivity;->extDir({CONTEXT}{string}){FILE}"
    # applyPending has more than sixteen registers, so pass its Context via a low register.
    text = once(text, f"""    invoke-static/range {{p0 .. p0}}, {PACKAGE}SaveFolder;->active({CONTEXT}){FILE}

    move-result-object v11

    invoke-static {{v11, v8}}, {legacy}""",
                f"""    move-object/from16 v11, p0
    invoke-static {{v11, v8}}, {current}""")
    text = once(text, f"    invoke-static {{v1, v0}}, {legacy}",
                f"    invoke-static {{p0, v0}}, {current}")
    write(name, text)
    localize(directory)
    # These Java implementations and all of their inner classes live in classes2.dex.
    for name in REPORT_CLASSES:
        (directory / (name + ".smali")).unlink()
        for file in directory.glob(name + "$*.smali"):
            file.unlink()
    # The extension DEX provides the shared browser and its original folder interfaces.
    (directory / "FolderBrowser.smali").unlink()
    for file in directory.glob("FolderBrowser$*.smali"):
        file.unlink()


def patch_native(data):
    # Keep the pinned host's native first-run writer and the regular 16:9 renderer option.
    prior = b"# the top screen as wide as the phone's screen\nwidescreen = match\nwide_render = 1"
    options = b"\nwidescreen = 16:9\nwide_render = 1"
    default = b"# the default top screen aspect ratio is 16:9".ljust(len(prior) - len(options)) + options
    data = once(data, prior, default)
    for suffix in (b"/", b"/00000000/{:08x}/"):
        original = b"{}Nintendo 3DS/{}/{}/extdata" + suffix + b"\0"
        replacement = original.replace(b"extdata", b"extitle")
        data = once(data, original, replacement)
    return once(data, b"/extdata/00000000/%08x\0", b"/extitle/00000000/%08x\0")


def compile_extension(work, java, javac, android_jar, d8):
    sources = sorted((ROOT / "android/app/src/main/java").rglob("*.java"))
    r = work / "R.java"
    # The primary DEX localizer no longer owns these classes. Apply its existing
    # literal table before javac, leaving the checked-in Java and Spanish strings intact.
    literal = r'"(?:[^"\\\n]|\\.)*"'
    chain = re.compile(literal + r'(?:\s*\+\s*' + literal + r')*')
    for i, source in enumerate(sources):
        if source.stem not in REPORT_CLASSES:
            continue
        labels = {**COMMON, **SCREENS[source.stem]} if source.stem in SCREENS else {}
        def replace_label(match):
            key = "".join(json.loads(t) for t in re.findall(literal, match[0]))
            translated = labels.get(key, key).replace("MH4U", "MH4G")
            return match[0] if translated == key else json.dumps(translated, ensure_ascii=False)
        localized = work / source.name
        localized.write_text(chain.sub(replace_label, source.read_text(encoding="utf-8")), encoding="utf-8")
        sources[i] = localized
    # Only the launcher icon is referenced by the Java sources. The classes
    # using that resource stay in the original DEX.
    r.write_text("package com.mh4u.port; final class R { static final class mipmap { "
                 "static final int ic_launcher = 0; } }", encoding="utf-8")
    args = work / "sources.txt"
    args.write_text("\n".join(f'"{file.as_posix()}"' for file in [*sources, r]), encoding="utf-8")
    classes = work / "classes"
    classes.mkdir()
    subprocess.run([javac, "-encoding", "UTF-8", "--release", "8", "-classpath", android_jar,
                    "-d", classes, "@" + str(args)], check=True)
    input_jar = work / "extension.jar"
    keep = ("AspectReminder","TouchDials","GesturePad","DialEditor","NativeItemIcons","TowerPanel", "PadEditor", "PadBridge", "SaveBrowse", "SaveBrowseSearch", "GearPaths", "OriginalQuests", "PathRules", "GearGX", "GearList", "BoxMod", "BoxUi", "GameImports", "FolderBrowser", "ImportCenter", "SaveParts", "TexturePackCheck", "GearHud", "GearPowerLog",
            "GearUpdates", "GearVersion", "CheatVariables", "CodeVariants") + REPORT_CLASSES
    with zipfile.ZipFile(input_jar, "w") as jar:
        for file in (classes / "com/mh4u/port").glob("*.class"):
            if file.stem.split("$", 1)[0] in keep:
                jar.write(file, file.relative_to(classes).as_posix())
    dex_dir = work / "dex"
    dex_dir.mkdir()
    subprocess.run([java, "-cp", d8, "com.android.tools.r8.D8", "--min-api", "28",
                    "--lib", android_jar, "--output", dex_dir, input_jar], check=True)
    return (dex_dir / "classes.dex").read_bytes()


def compile_wardrobe(work, llvm):
    n = ROOT / "mh4n/native"
    lib = work / "libwardrobe.so"
    import os
    compiler = Path(os.environ.get("GEAR_NDK_BIN", llvm)) / ("clang++.exe" if sys.platform == "win32" else "clang++")
    subprocess.run([compiler, "--target=aarch64-linux-android28", "-shared", "-fPIC", "-std=c++20",
                    "-O1", "-fvisibility=hidden", "-static-libstdc++", "-Wl,--strip-all",
                    "-Wl,-z,max-page-size=16384,-soname,libwardrobe.so,--exclude-libs,ALL",
                    "-I"+str(ROOT/"mh4n/port/src"), "-I"+str(n/"third_party/fmt/include"),
                    "-ffile-prefix-map="+str(ROOT)+"=.", "-I"+str(n/"include"), ROOT/"box/bridge.cpp", ROOT/"scripts/radial92.cpp",
                    n/"src/services/cfg/sha256.cpp", "-ldl", "-llog", "-o", lib], check=True)
    return lib.read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--apktool", required=True, type=Path)
    parser.add_argument("--android-jar", required=True, type=Path)
    parser.add_argument("--d8", required=True, type=Path)
    parser.add_argument("--upstream-apk", required=True, type=Path, help="official MH4U 1.0.2.5 APK")
    parser.add_argument("--font", required=True, type=Path, help="pinned Noto Sans SC variable font")
    parser.add_argument("--llvm-bin", required=True, type=Path, help="Android LLVM executable directory")
    parser.add_argument("--public-source", type=Path, default=ROOT)
    parser.add_argument("--java", default="java")
    parser.add_argument("--javac", default="javac")
    args = parser.parse_args()
    if hashlib.sha256(args.original.read_bytes()).hexdigest() != SOURCE_SHA256:
        parser.error("the APK does not match the verified v36")
    notes = RELEASE_NOTES.read_bytes()
    entries = json.loads(notes)
    if (str(APK_VERSION_CODE) not in entries or not all(
            re.fullmatch(r"[1-9][0-9]*", key) and isinstance(value, str) and value.strip()
            for key, value in entries.items())):
        parser.error(f"missing or invalid release notes for v{APK_VERSION_CODE}")
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(args.original) as original:
        work = Path(tmp)
        extension = compile_extension(work, args.java, args.javac, args.android_jar, args.d8)
        minimal = work / "v36.apk"
        with zipfile.ZipFile(minimal, "w") as apk:
            for name in ("classes.dex", "AndroidManifest.xml", "resources.arsc"):
                apk.writestr(name, original.read(name))
        tool = [args.java, "-jar", args.apktool]
        project = work / "decoded"
        subprocess.run([*tool, "d", "-r", str(minimal), "-o", str(project)], check=True)
        patch_smali(project)
        rebuilt = work / "rebuilt.apk"
        subprocess.run([*tool, "b", str(project), "-o", str(rebuilt)], check=True)
        with zipfile.ZipFile(rebuilt) as result:
            dex = result.read("classes.dex")
        manifest = bytearray(original.read("AndroidManifest.xml"))
        version_at = 0x1428
        if manifest[version_at:version_at + 8] != bytes.fromhex("08 00 00 10 24 00 00 00"):
            raise ValueError("unexpected versionCode in the v36 APK")
        struct.pack_into("<I", manifest, version_at + 4, APK_VERSION_CODE)
        lib = "lib/arm64-v8a/libmain.so"
        sys.path.insert(0, str(args.public_source.resolve() / "scripts"))
        from gear_official_host import patch_official_host
        from patch_local_gear_apk import BUILDER_ASSET, builder_library_id, patch_builder_zip

        with zipfile.ZipFile(args.upstream_apk) as source:
            localized_host = patch_official_host(source.read(lib), args.llvm_bin, args.font, vertex_cache=True,
                                                version=APK_VERSION_CODE)
        builder = patch_builder_zip(original.read(BUILDER_ASSET), upgrade=True)
        wardrobe = compile_wardrobe(work, args.llvm_bin)
        if builder_library_id(builder).strip() != original.read("assets/code_library_id.txt").strip():
            raise ValueError("the upgraded builder changed the code library ABI")
        from gear_graphics import patch_graphics
        replacements = {"AndroidManifest.xml": manifest, "classes.dex": dex, lib: patch_graphics(patch_native(localized_host), args.llvm_bin),
                        BUILDER_ASSET: builder}
        with zipfile.ZipFile(args.output, "x") as output:
            for entry in original.infolist():
                if not entry.filename.startswith("META-INF/"):
                    data = replacements[entry.filename] if entry.filename in replacements else original.read(entry)
                    output.writestr(entry, data)
            output.writestr("lib/arm64-v8a/libwardrobe.so", wardrobe, compress_type=zipfile.ZIP_DEFLATED)
            output.writestr("classes2.dex", extension, compress_type=zipfile.ZIP_DEFLATED)
            output.writestr("assets/wardrobe.menu", (ROOT / "box" / "wardrobe.menu").read_bytes().replace(b"\r\n", b"\n"),
                            compress_type=zipfile.ZIP_DEFLATED)
            output.writestr("assets/" + RELEASE_NOTES.name, notes, compress_type=zipfile.ZIP_DEFLATED)
            output.writestr("assets/dial-icons.tsv", (RELEASE_NOTES.parent / "dial-icons.tsv").read_bytes(), compress_type=zipfile.ZIP_DEFLATED)
            output.writestr("assets/dial-items.tsv", (RELEASE_NOTES.parent / "dial-items.tsv").read_bytes(), compress_type=zipfile.ZIP_DEFLATED)
            quests = (RELEASE_NOTES.parent / "original-quests.zip").read_bytes()
            if hashlib.sha256(quests).hexdigest() != "67032f32591931ffb3a9c83c662bcef6ebcedc5c13dc37614c839db972578d36":
                raise ValueError("unexpected original quest archive")
            output.writestr("assets/original-quests.zip", quests, compress_type=zipfile.ZIP_STORED)


if __name__ == "__main__":
    main()

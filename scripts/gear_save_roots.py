"""Teach the branded Gear save-folder picker both names of a shared save root.

The packaged Java classes come from the pinned Gear APK. These edits mirror
SaveFolder.resolve and SaveFolderActivity.browse/picked in the source tree.
"""
import re
from pathlib import Path


def patch_save_roots(smali_root: Path) -> None:
    package = smali_root / "com" / "mh4u" / "port"
    folder_path = package / "SaveFolder.smali"
    activity_path = package / "SaveFolderActivity.smali"
    imports_path = package / "SaveActivity.smali"
    folder = folder_path.read_text(encoding="utf-8")
    activity = activity_path.read_text(encoding="utf-8")
    imports = imports_path.read_text(encoding="utf-8")
    owner = "Lcom/mh4u/port/SaveFolder;"
    info = "Lcom/mh4u/port/SaveFolder$Info;"
    file = "Ljava/io/File;"
    string = "Ljava/lang/String;"

    def replace_method(text: str, signature: str, replacement: str) -> str:
        pattern = r"(?ms)^\.method " + re.escape(signature) + r"\n.*?^\.end method$"
        updated, count = re.subn(pattern, lambda _: replacement.strip(), text)
        if count != 1:
            raise ValueError(f"Gear save picker: expected one method {signature}, found {count}")
        return updated

    def replace_once(text: str, old: str, new: str) -> str:
        if text.count(old) != 1:
            raise ValueError(f"Gear save picker: unexpected instruction sequence {old!r}")
        return text.replace(old, new)

    if '.field static final SUB:Ljava/lang/String; = "MH4G save"' not in folder:
        raise ValueError("Gear save picker: brand the folder name before adding legacy compatibility")

    resolve = f"""
.method static namedRoot({string})Z
    .locals 1
    const-string v0, "MH4G save"
    invoke-virtual {{v0, p0}}, {string}->equals(Ljava/lang/Object;)Z
    move-result v0
    if-nez v0, :done
    const-string v0, "MH4U save"
    invoke-virtual {{v0, p0}}, {string}->equals(Ljava/lang/Object;)Z
    move-result v0
    :done
    return v0
.end method

.method static resolve({file}{file}){file}
    .locals 1
    if-eqz p1, :choose
    invoke-virtual {{p1}}, {file}->getName(){string}
    move-result-object v0
    invoke-static {{v0}}, {owner}->namedRoot({string})Z
    move-result v0
    if-eqz v0, :choose
    invoke-virtual {{p1}}, {file}->getParentFile(){file}
    move-result-object v0
    invoke-virtual {{p0, v0}}, {file}->equals(Ljava/lang/Object;)Z
    move-result v0
    if-eqz v0, :choose
    return-object p1
    :choose
    invoke-static {{p0}}, {owner}->resolve({file}){file}
    move-result-object v0
    return-object v0
.end method

.method static resolve({file}){file}
    .locals 3
    invoke-virtual {{p0}}, {file}->getName(){string}
    move-result-object v0
    invoke-static {{v0}}, {owner}->namedRoot({string})Z
    move-result v0
    if-nez v0, :picked
    invoke-static {{p0}}, {owner}->describe({file}){info}
    move-result-object v0
    iget-boolean v0, v0, {info}->valid:Z
    if-nez v0, :picked

    new-instance v0, {file}
    const-string v2, "MH4G save"
    invoke-direct {{v0, p0, v2}}, {file}-><init>({file}{string})V
    new-instance v1, {file}
    const-string v2, "MH4U save"
    invoke-direct {{v1, p0, v2}}, {file}-><init>({file}{string})V
    invoke-virtual {{v1}}, {file}->isDirectory()Z
    move-result v2
    if-eqz v2, :new
    invoke-virtual {{v0}}, {file}->isDirectory()Z
    move-result v2
    if-eqz v2, :old
    invoke-static {{v1}}, {owner}->describe({file}){info}
    move-result-object v2
    iget-boolean v2, v2, {info}->valid:Z
    if-eqz v2, :new
    invoke-static {{v0}}, {owner}->describe({file}){info}
    move-result-object v2
    iget-boolean v2, v2, {info}->valid:Z
    if-nez v2, :new
    :old
    return-object v1
    :new
    return-object v0
    :picked
    return-object p0
.end method
"""
    folder = replace_method(folder, f"static resolve({file}){file}", resolve)
    check = f"""
.method static holdsSave({file})Z
    .locals 1
    invoke-static {{p0}}, {owner}->resolve({file}){file}
    move-result-object v0
    invoke-static {{v0}}, {owner}->describe({file}){info}
    move-result-object v0
    iget-boolean v0, v0, {info}->valid:Z
    return v0
.end method
"""
    folder = replace_method(folder, f"static holdsSave({file})Z", check)
    activity = replace_once(
        activity,
        f'const-string v2, "MH4G save"\n\n    invoke-virtual {{v1, v2}}, {string}->equals(Ljava/lang/Object;)Z',
        f"invoke-static {{v1}}, {owner}->namedRoot({string})Z",
    )
    activity = replace_once(
        activity,
        f"invoke-static {{p1}}, {owner}->resolve({file}){file}",
        f"invoke-static {{p0}}, {owner}->chosen(Landroid/content/Context;){file}\n"
        f"    move-result-object v0\n"
        f"    invoke-static {{p1, v0}}, {owner}->resolve({file}{file}){file}",
    )
    # The Japanese Android build always has a Japanese fallback when no game
    # header is present. A stale save from another region is not a game header.
    header_fallback = re.compile(r"(?ms)^(    :catch_0\n    :goto_3\n)    sget-object v1, .*?^    return-object p0\n(?=\.end method)")
    signature = f"static gameTitle(Landroid/content/Context;){string}"
    start = folder.index(".method " + signature)
    end = folder.index(".end method", start)
    method, count = header_fallback.subn(
        r'\1    const-string p0, "0011d700"\n    return-object p0\n', folder[start:end] + ".end method"
    )
    if count != 1:
        raise ValueError("Gear save picker: unexpected game-title fallback")
    folder = folder[:start] + method + folder[end + len(".end method"):]

    # Android's external storage is case-sensitive on some devices. Look for
    # the upper-case title only if the normal Japanese candidate fails.
    lookup = f"""    invoke-static {{v12}}, Lcom/mh4u/port/SaveActivity;->quick({file})Z

    move-result v11

    if-eqz v11, :cond_1

    invoke-interface {{v0, v12}}, Ljava/util/List;->add(Ljava/lang/Object;)Z"""
    both = f"""    invoke-static {{v12}}, Lcom/mh4u/port/SaveActivity;->quick({file})Z
    move-result v11
    if-nez v11, :save_candidate
    const/4 v11, 0x2
    if-ne v10, v11, :cond_1
    new-instance v12, {file}
    const-string v11, "title/00040000/0011D700/data/00000001"
    invoke-direct {{v12, v7, v11}}, {file}-><init>({file}{string})V
    invoke-static {{v12}}, Lcom/mh4u/port/SaveActivity;->quick({file})Z
    move-result v11
    if-eqz v11, :cond_1
    :save_candidate
    invoke-interface {{v0, v12}}, Ljava/util/List;->add(Ljava/lang/Object;)Z"""
    imports = replace_once(imports, lookup, both)
    imports_path.write_text(imports, encoding="utf-8")
    folder_path.write_text(folder, encoding="utf-8")
    activity_path.write_text(activity, encoding="utf-8")

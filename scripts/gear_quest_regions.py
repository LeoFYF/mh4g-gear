"""Apply regional quest and DLC import changes to the pinned Gear bytecode.

Mirrors ExtraImportActivity.find/titleOf/problem and DlcImport.check. Keep Gear's
existing UI and Android document picker, including its synthetic callback methods.
"""
import re
from pathlib import Path


def patch_quest_regions(smali_root: Path) -> None:
    package = smali_root / "com" / "mh4u" / "port"
    activity_path = package / "ExtraImportActivity.smali"
    dlc_path = package / "DlcImport.smali"
    activity = activity_path.read_text(encoding="utf-8")
    dlc = dlc_path.read_text(encoding="utf-8")
    owner = "Lcom/mh4u/port/ExtraImportActivity;"
    found = "Lcom/mh4u/port/ExtraImportActivity$Found;"
    string = "Ljava/lang/String;"
    old_signature = f"find(Ljava/io/File;I){found}"
    new_signature = f"find(Ljava/io/File;I{string}){found}"

    def replace_once(text: str, before: str, after: str) -> str:
        if text.count(before) != 1:
            raise ValueError(f"Gear quest import: expected one {before!r}")
        return text.replace(before, after)

    def replace_range(text: str, first: str, last: str, after: str) -> str:
        pattern = re.escape(first) + ".*?" + re.escape(last)
        updated, count = re.subn(pattern, lambda _: after, text, flags=re.S)
        if count != 1:
            raise ValueError(f"Gear quest import: unexpected instructions between {first!r} and {last!r}")
        return updated

    # Keep the existing USA/EUR checks and look at each path component case-insensitively.
    anchor = '    .line 254\n    const-string v1, "00001263"'
    activity = replace_once(activity, anchor, f'''    const-string v1, "000011d7"
    invoke-virtual {{v0, v1}}, {string}->equals(Ljava/lang/Object;)Z
    move-result v1
    if-nez v1, :jp_quest_path
    const-string v1, "0x011d7"
    invoke-virtual {{v0, v1}}, {string}->contains(Ljava/lang/CharSequence;)Z
    move-result v1
    if-eqz v1, :other_quest_path
    :jp_quest_path
    const-string v1, "0011d700"
    return-object v1
    :other_quest_path
{anchor}''')

    activity = replace_once(activity, ".method private static " + old_signature, ".method private static " + new_signature)
    set_title = f"iput-object v1, v0, {found}->title:{string}"
    activity = replace_once(activity, set_title + "\n\n    return-object v0", f"""{set_title}
    move-object/from16 v3, p2
    if-eqz v3, :keep_quest
    if-eqz v1, :keep_quest
    invoke-virtual {{v3, v1}}, {string}->equals(Ljava/lang/Object;)Z
    move-result v3
    if-nez v3, :keep_quest
    const/4 v0, 0x0
    :keep_quest
    return-object v0""")
    activity = replace_once(activity, "new-array v15, v7, [Ljava/lang/String;",
                             "const/4 v7, 0x4\n    new-array v15, v7, [Ljava/lang/String;")
    activity = replace_once(activity, "aput-object v16, v15, v8\n\n    :goto_3\n", """aput-object v16, v15, v8
    const/4 v8, 0x2
    const-string v16, "000011D7"
    aput-object v16, v15, v8
    const/4 v8, 0x3
    const-string v16, "000011d7"
    aput-object v16, v15, v8

    :goto_3
    array-length v7, v15
""")
    for a, b in (("v2", "v3"), ("v3", "v5")):
        activity = replace_once(activity, f"invoke-static {{{a}, {b}}}, {owner}->{old_signature}",
                                f"move-object/from16 v7, p2\n    invoke-static {{{a}, {b}, v7}}, {owner}->{new_signature}")
    # Prefer this game's files in a multi-region SD tree; the second search reports the
    # original cross-region error if the only available candidate is foreign.
    activity = replace_once(activity, f"invoke-static {{p1, v0}}, {owner}->{old_signature}\n\n    move-result-object v0",
                            f"""invoke-direct {{p0}}, {owner}->playerTitle(){string}
    move-result-object v1
    invoke-static {{p1, v0, v1}}, {owner}->{new_signature}
    move-result-object v0
    if-nez v0, :quest_found
    const/4 v0, 0x0
    invoke-static {{p1, v0, v0}}, {owner}->{new_signature}
    move-result-object v0
    :quest_found""")
    activity = replace_range(activity, "    .line 378\n", "    :goto_7\n    return-object p1",
                             f"""    iget-boolean v0, p0, {owner}->es:Z
    if-eqz v0, :wrong_quest_region_en
    const-string p1, "Esas misiones son de otra región. Elige las de la misma región que tu juego."
    return-object p1
    :wrong_quest_region_en
    const-string p1, "Those quests are from a different region. Choose quests for your game's region."
    return-object p1""")

    check_head = "if-nez v3, :cond_3\n\n    .line 301"
    dlc = replace_once(dlc, check_head, f'''if-nez v3, :cond_3
    const-string v3, "0011d700"
    invoke-virtual {{v0, v3}}, {string}->equals(Ljava/lang/Object;)Z
    move-result v3
    if-nez v3, :cond_3

    .line 301''')
    dlc = replace_range(dlc, "    .line 303\n    new-instance p2,", "    .line 305\n    :cond_6",
                        f"""    const-string v0, "Ese DLC es de otra región. Elige el DLC de la misma región que tu juego."
    const-string v1, "That DLC is from a different region. Choose DLC for your game's region."
    invoke-direct {{p0, v0, v1}}, Lcom/mh4u/port/DlcImport;->t({string}{string}){string}
    move-result-object v0
    iput-object v0, p1, Lcom/mh4u/port/DlcImport$Title;->problem:{string}
    goto/16 :goto_4

    .line 305
    :cond_6""")
    activity_path.write_text(activity, encoding="utf-8")
    dlc_path.write_text(dlc, encoding="utf-8")

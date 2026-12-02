"""Simplified Chinese UI for Gear's MH4G import and on-device build screens."""
import json
from pathlib import Path


COMMON = {
    "Back": "返回",
    "Build": "开始构建",
    "Build on this phone": "在本机构建",
    "Cancel": "取消",
    "Continue": "继续",
    "Choose folder": "选择文件夹",
    "Choose a folder": "选择文件夹",
    "Choose the decrypted Japanese MH4G game and its matching v1.2 Chinese update (.cia). Disable code mods for this build.":
        "请选择同时包含已解密的日版 MH4G 本体和对应 1.2 汉化更新（.cia）的文件夹。构建时请关闭代码模组。",
    "Exit": "退出",
    "Give permission": "授予权限",
    "Give permission and choose folder": "授予权限并选择文件夹",
    "OK": "知道了",
    "Play": "开始游戏",
    "Try again": "重试",
    "This device has no folder picker.": "此设备没有可用的文件夹选择器。",
    "This phone has no folder picker.": "此设备没有可用的文件夹选择器。",
    "The game has no permission to read your folders: choose the game folder again in Settings to give it.":
        "应用没有读取文件夹的权限。请到设置重新选择游戏目录并授权。",
    "The game restarts: save first if you have progress to keep.": "游戏会重启。请先保存进度。",
}

GAME = {
    "GAME FILES": "导入游戏文件",
    "Choose the folder that holds your copy of the game. It is read from there: nothing is copied.":
        "把已解密的日版 MH4G 本体和 1.2 汉化更新放在同一个文件夹里，再选择整个文件夹。",
    "THE FOLDER MUST LOOK LIKE THIS": "游戏文件夹示例",
    "WHAT EACH ONE MUST BE": "选择与构建",
    "• The decrypted MH4G Japanese game and its v1.2 Chinese update (.cia). Any filenames.\n"
    "• Build libmh4g_code_native.so once on this phone or with the PC builder.\n"
    "• Keep the game, update and library together. Choose that folder.":
        "• 本体为 .3ds 或 .cci，1.2 汉化更新为 .cia。文件名可自定，压缩包需先解压。\n"
        "• 点「选择文件夹」，找到该目录，再点「使用此文件夹」。\n"
        "• 首次使用时点「在本机构建」。构建生成的 .so 和 .id 会放在同一目录，下次可直接使用。",
    "Your folder": "游戏文件夹",
    "├─ the game (.3ds or .cci)": "├─ 日版 MH4G 本体（.3ds / .cci）",
    "├─ the 1.2 update (.cia)": "├─ 1.2 汉化更新（.cia）",
    "└─ mods (if you like)": "└─ mods （可选）",
    "CHOOSE THE GAME'S FOLDER": "选择游戏文件夹",
    "Go into the folder that holds the game and its update.": "进入同时存放本体和 1.2 汉化更新的文件夹。",
    "The game and its update are not in ": "未在此处找到游戏本体和 1.2 更新：",
    ". Choose the folder that holds them.": "。请选择同时包含两者的文件夹。",
    "Checking the files...": "正在检查游戏文件…",
    "The game (.3ds or .cci, decrypted) is missing, beside the update.": "更新所在目录缺少已解密的游戏本体（.3ds 或 .cci）。",
    "The 1.2 update (.cia, decrypted) is missing, beside the game.": "游戏本体所在目录缺少已解密的 1.2 汉化更新（.cia）。",
    "libmh4g_code_native.so is missing from that folder. Make it on this phone (Build on this phone) or on a PC with the guide's tool.":
        "此目录缺少游戏库。点「在本机构建」，或用电脑构建后将 .so 和 .id 一起放入目录。",
    "libmh4g_code_native.so is not an Android (arm64) library. Make it again on this phone or with the guide's tool.":
        "此 .so 不是 Android ARM64 游戏库。请用本版本工具重新构建。",
    "The libmh4g_code_native.so and the libmh4g_code_native.id beside it come from different builds (copied from two places). Copy both files of the same build together, made with this version's tool, and don't use a library someone else made.":
        "目录中的 .so 和 .id 来自不同次构建。请把同一次构建生成的两个文件放在一起。",
    "This libmh4g_code_native.so has no libmh4g_code_native.id beside it: it was made with an older version of the tool. Make it again with this version's tool and copy both files to the folder.":
        "游戏库没有配套的 .id 文件。请用本版工具重新构建，将 .so 和 .id 一起放入游戏目录。",
    "This libmh4g_code_native.so is from another version of the app. Make it again with this version's tool and copy both files (libmh4g_code_native.so and libmh4g_code_native.id) to the folder.":
        "游戏库与当前版本不兼容。请用本版工具重新构建，并保留同一次构建的 .so 和 .id。",
    "That location can't be used. Find the folder in the phone's storage or on the SD card.": "此位置不可用。请选择手机内部存储或 SD 卡中的文件夹。",
    "Turn on access to all files and come back. The game only reads that folder: it changes nothing.": "请开启「所有文件访问权限」后返回。选择目录时应用只读取游戏文件。",
    "The game lost its permission to read the folder. Please give it again.": "应用已失去读取该目录的权限，请重新授权。",
    "The files are no longer in ": "在原目录找不到游戏文件：",
    ". Choose where they are now.": "。请重新选择当前目录。",
    "Done: it will be used the next time you open the game.": "已保存。下次打开游戏时生效。",
    "THE GAME USES ITS PRIVATE FOLDER": "游戏使用应用内部目录",
    "Another app (a file manager, for example through Shizuku) made the game's folder, ":
        "游戏目录由其他应用创建：",
    ", and Android won't let the game write in it. So the game keeps its settings, its log and your save in its private folder, and copied its own files there; anything else in that folder stays where it is. To take your save elsewhere, use Settings, System, Your game: Export save or Save folder.":
        "。Android 未授予写入权限，因此设置、日志和存档保存在应用内部。要迁移存档，请打开「设置 → 系统 → 你的游戏 → 导出存档 / 存档文件夹」。",
    "The folder chosen couldn't be kept: Android won't let the game write in ": "无法保存所选目录。Android 不允许应用写入：",
    ". Share the log from Settings.": "。可在设置中分享日志。",
}

PICKER = {
    "Phone storage": "内部存储", "SD card": "SD 卡", "Up": "上一级", "(no folders)": "（没有子文件夹）",
    "Use this folder": "使用此文件夹", "Android's picker": "系统文件夹选择器",
}

BUILD = {
    "BUILD THE GAME CODE": "构建游戏库", "WHAT IT USES": "构建输入", "WHAT IT NEEDS": "构建前准备",
    "HOW IT GOES": "构建进度", "Build the game code": "构建游戏库", "Building the game code": "正在构建游戏库",
    "The game's code is made once, on this phone, from your own copy. Nothing is sent anywhere.":
        "用同一目录里的日版 MH4G 本体和 1.2 汉化更新在手机上生成游戏库。已有兼容游戏库时可直接开始游戏。",
    "Change the code mods": "更改代码模组", "Code mods: none": "代码模组：无", "Code mods: ": "代码模组：",
    "the folder's mods/: ": "mods/ 文件夹：", "the ones on in Settings: ": "设置中启用：",
    "Start over": "从头构建", "START OVER?": "从头构建？", "Start over and delete the tools": "从头构建并删除工具",
    "What the unfinished build left (": "将清理上次未完成的构建缓存（",
    ") is deleted: its work files and the record it went on from. The next time you tap Build, it starts from the beginning.\n\nThe downloaded tools (":
        "）。下次构建会从头开始。\n\n已下载的工具（",
    ") stay, unless you choose to delete them too. The library already in your folder is not touched.":
        "）会保留，除非选择一并删除。游戏目录中已有的游戏库会保留。",
    "DELETE THE TOOLS": "删除构建工具", "Delete": "删除", "Delete the tools (": "删除构建工具（",
    "The tools and anything left from a build are deleted (": "将删除已下载的工具和构建缓存（",
    "). The library you already made stays in your folder. If you build it again, they are downloaded again.":
        "）。已生成的游戏库会保留。下次构建会重新下载工具。",
    "Choose the game's folder first.": "请先选择包含本体和 1.2 更新的游戏目录。",
    "Tap Build to start.": "点「开始构建」继续。",
    "The game or its update is missing from the folder.": "所选目录缺少游戏本体或 1.2 汉化更新。",
    "CANCEL?": "暂停构建？", "Cancel the build": "暂停构建", "Keep building": "继续构建",
    "What is done is kept: the next time it goes on from where it stopped.": "进度会保留，下次可继续构建。",
    "NOT ENOUGH SPACE": "存储空间不足", "No space": "空间不足",
    "It needs ": "需要 ", " free on the phone and there are ": " 可用空间，目前剩余 ",
    ". Free some space and try again.": "。请清理空间后重试。",
    "Folder: ": "游戏目录：", "none chosen": "尚未选择", "Game: ": "游戏本体：", "Update: ": "1.2 更新：",
    "missing (.3ds or .cci)": "缺少 .3ds 或 .cci", "missing (1.2 .cia)": "缺少 1.2 更新（.cia）",
    "Makes: ": "输出：", " (+ .id), in the folder": " 和配套 .id，存到游戏目录",
    " (already here)": "（已就绪）", "Time: ": "已用时间：", " · about ": " · 预计剩余 ", " left": "",
    "\nIt goes on with the screen off or in another app. Keep the phone charging.": "\n熄屏或切换应用后可继续运行。",
    "Details: ": "详细日志：", "Done in ": "总耗时 ",
    "The library is in your folder, beside the game. If you change the code mod, build it again.":
        "游戏库已写入游戏目录。保留配套的 .so 和 .id，下次可直接开始游戏。",
    "The last build was interrupted: it goes on from where it stopped.\n\n": "上次构建中断，可复用已完成的步骤。\n\n",
    "• The first time it downloads the tools, about ": "• 首次会下载构建工具，约 ",
    ": Python (python.org) and Zig (PyPI), free software. It never downloads anything of the game.\n":
        "。工具包含 Python 和 Zig，游戏文件由你提供。\n",
    "• The tools are already on the phone.\n": "• 构建工具已经下载。\n",
    "• Space: it needs ": "• 构建需要可用空间 ", " free while it builds (there are ": "（当前剩余 ",
    "). When it ends the temporary files go and the tools stay (": "）。构建完成后会保留工具和可复用的缓存（工具约 ",
    "• Time: 15 minutes to 2 hours depending on the phone. It goes on with the screen off and, if it is cut, it goes on from where it stopped.\n":
        "• 首次编译时间因设备而异。构建中断后可点「继续构建」，已经完成的部分可以复用。\n",
    "• The phone gets warm: keep it charging, out of its case if you can. Warm, it goes slower; too hot, it pauses by itself until it cools down.":
        "• 温度较高时会降速或暂停，冷却后自动继续。",
    "Stopped at: ": "停在：", "Cancelled. You can go on whenever you like.": "已暂停，可随时继续构建。",
    "The game code is ready.": "游戏库已就绪。", "The game code is ready": "游戏库已就绪",
    "The game code couldn't be built": "游戏库构建失败", "Tap to play.": "点按开始游戏。", "Tap to see why.": "点按查看失败原因。",
    "Restart the game": "重启游戏", "Go on": "继续构建", "Hide": "隐藏窗口", "Deleting…": "正在删除…",
    "Download the tools": "下载构建工具", "Read your game files": "读取游戏文件", "Translate the game's code": "转换游戏代码",
    "Compile": "编译", "Install the library": "写入游戏库", "Downloading ": "正在下载 ", "Setting up ": "正在准备 ",
    " functions": " 个函数", " files": " 个文件", "%d min %02d s": "%d 分 %02d 秒", " s": " 秒",
    " (battery at %.0f °C)": "（电池温度 %.0f °C）", "Paused: the phone is too hot": "设备温度过高，已暂停",
    ". It goes on by itself when it cools down.": "。冷却后自动继续。",
    "Slower: the phone is warm. ": "设备温度较高，已降速。 ",
    "Paused: the battery is low. Plug in the charger.": "电量较低，构建已暂停。请连接充电器。",
    "The build stopped. Try again: it goes on from where it stopped.": "构建已停止。重试可接着上次继续。",
    "The library couldn't be copied to the game's folder. Check the space and the access to the folder.":
        "无法写入游戏库。请检查存储空间和游戏目录的写入权限。",
    "The tools couldn't be downloaded. Check the internet connection and try again: the download goes on from where it stopped.":
        "下载构建工具失败。请检查网络后重试，下载可以续传。",
    "This version of the app's tools don't match the app. Install the app again from the official page.":
        "构建工具和应用版本不匹配。请从 MH4G Gear 项目重新获取同一版本。",
    "There isn't enough free space on the phone. Free some (it needs about 1 GB while it builds) and try again: it goes on from where it stopped.":
        "手机存储空间不足。请预留约 1 GB，再继续构建。",
    "The tool failed while building the code. Try again (it goes on from where it stopped); if it fails again, share the build's log.":
        "生成代码时失败。请重试；若仍失败，请分享构建日志。",
    "The game's folder can't be written. Choose a folder in the phone's storage or on an SD card the game has access to.":
        "无法写入游戏目录。请选择内部存储或 SD 卡中有写权限的文件夹。",
    "The phone ran out of memory. Close the other apps and try again: it goes on from where it stopped.":
        "运行内存不足。关闭其他应用后重试，已完成的进度会保留。",
}

DUMP = {
    "This is not a 3DS game.": "此文件不是 3DS 游戏。",
    "This is not a 3DS game (.3ds, .cci, .cxi or .cia).": "此文件不是可识别的 3DS 文件，请选择游戏本体和更新。",
    "The file could not be read.": "无法读取文件。", "The file ends too early (a copy cut short?).": "文件长度异常，可能没有复制完整。",
    "The ExeFS is damaged.": "ExeFS 数据已损坏。", "The game has no ExeFS.": "游戏文件缺少 ExeFS。",
    "The game's partition is empty.": "游戏分区为空。", "This .cia is not one the app knows.": "无法识别此 .cia。",
    "The .cia is encrypted: it has to be a decrypted copy of your own.": "此 .cia 仍处于加密状态。请选择自己已解密的副本。",
    "The .cia has no game content.": "此 .cia 缺少游戏内容。", "The update's code is damaged.": "更新文件中的代码已损坏。",
    "The update has no code.": "更新文件缺少代码。", "The update has no exheader.": "更新文件缺少 exheader。",
    "The update is not this game's: they have to be of the same region.": "更新与本体不匹配。请选择同地区的日版 MH4G 本体和 1.2 汉化更新。",
    "The second file is not an update: it has to be the 1.2 update's .cia.": "第二个文件不是更新。请选择 1.2 汉化更新的 .cia。",
    "The game is not Monster Hunter 4G.": "这不是日版《怪物猎人 4G》。",
    "The game or its update is encrypted: they have to be decrypted copies of your own.": "本体或更新仍处于加密状态。请选择已解密的副本。",
    "The game's files could not be read: ": "无法读取游戏文件：",
}

SAVE = {
    "IMPORT SAVE": "导入存档", "EXPORT SAVE": "导出存档", "SAVE IMPORTED": "存档已导入",
    "THE SAVE WASN'T IMPORTED": "未能导入存档", "IT CAN'T BE IMPORTED": "无法导入存档",
    "Choose where to bring the save from. The current one is kept in save_backups before it is replaced.":
        "完整导入（猎人、装备套装、道具袋预设和活动任务）：选择 Nintendo 3DS 文件夹。"
        "\n同一组 ID0/ID1 下应同时有这两个目录："
        "\n主存档：title/00040000/0011D700/data/00000001/（system、user1 等）"
        "\n追加数据：extdata/00000000/000011D7/user/"
        "\n只导入主存档时，可直接选择含 system 和 user1 的 00000001 文件夹。当前存档会备份到 save_backups。",
    'Choose a folder and a new one is made there, "MH4G save" with the date, with the save (and the guild cards, event quests and the Palico) as Azahar and Citra use it. It copies what you last saved in the game.':
        "请选择导出位置。应用会创建带日期的 MH4G save 文件夹，按模拟器目录格式导出主存档和已有的追加数据。",
    "CHOOSE YOUR SAVE'S FOLDER": "选择日版 MH4G 存档文件夹",
    "Go into your save's folder (system, user1...) or your emulator's (sdmc).":
        "完整导入请选择含同一组 title 和 extdata 的 Nintendo 3DS 文件夹。只导入猎人时，选择含 system、user1 等文件的 00000001。",
    "Looking for the save in that folder...": "正在查找该目录中的存档…",
    "Looking for saves...": "正在查找存档…",
    "There is no save to export yet.": "暂无可导出的存档。",
    "Tap the save to bring in, or choose its folder.": "点按要导入的存档，也可手动选择文件夹。",
    "The search found no MH4G save. Use Choose a folder and go to your save's folder (system, user1...) or your emulator's. A save inside another app's Android/data has to be copied out first.":
        "没有搜索到 MH4G 存档。请手动选择 Nintendo 3DS 或含 system 和 user1 的目录。其他应用 Android/data 下的备份需先复制到可访问的位置。",
    "There is no MH4G save in that folder. Choose the one with system and user1, or your emulator's sdmc folder.":
        "所选目录没有日版 MH4G 主存档。请选择 Nintendo 3DS，或直接选择含 system 和 user1 的文件夹。",
    "That holds the extra data (guild cards, event quests, Palico), not the save. The save is in title/00040000/0011d700/data/00000001 (Azahar, Citra) or in Checkpoint's \"saves\" backup. Event quests come in with Import DLC and event quests.":
        "此目录只有追加数据。要恢复完整存档，请选择同时包含主存档与追加数据的 Nintendo 3DS。只恢复活动任务时，请使用「导入 DLC 和活动任务」。",
    "There's a raw save image there (.sav, from a console's SD card or a cartridge dump): the game can't read it like that. Back the save up with Checkpoint or JKSM on the console and import that folder.":
        "应用需要解出的存档目录。请用 Checkpoint 或 JKSM 导出后再导入。",
    " If your save is in a .zip, unzip it first.": " 如果备份是 ZIP 压缩包，请先解压。",
    "That is the save the game uses now.": "游戏已经在使用这份存档。",
    "This save and the selected game must be from the same region.": "存档与游戏地区必须一致。",
    "That save is from another region's game (": "这是其他地区的存档（",
    ") and yours is ": "），当前游戏为 ",
    ": a save only works in a copy of the same region. Nothing was changed.": "。此存档无法用于当前游戏。",
    "The system file in that folder is ": "此目录里的 system 文件大小为 ",
    " bytes and MH4G's is 512: it isn't an MH4G save, or the copy is damaged. Nothing was changed.":
        " 字节。日版 MH4G 需要 512 字节的 system 文件，请检查备份是否完整。",
    "That folder has the hunter's file but not the system file that goes with it. Copy that one too (it's next to user1 in the save's folder) and import again.":
        "目录内有猎人文件，但缺少 system。请把与 user1 同目录的 system 一并复制后再导入。",
    "its system file is missing": "缺少 system 文件",
    " is cut short (": " 文件长度不足（",
    " of 81408 bytes): copy it again, with the emulator closed. Nothing was changed.":
        " / 81408 字节）。请关闭模拟器后重新复制。",
    "European game": "欧版游戏", "Japanese game": "日版游戏", "USA game": "美版游戏",
    "the European one": "欧版", "the Japanese one (Monster Hunter 4G)": "日版 MH4G", "the USA one": "美版",
    "1 hunter": "1 名猎人", " hunter": " 名猎人", " hunters": " 名猎人", " + extdata": " ＋追加数据",
    "The save couldn't be brought in: ": "导入失败：",
    "Your save is as it was. You can try again in Settings, System, Your game, Import save.":
        "原存档已保留。可从「设置 → 系统 → 你的游戏 → 导入存档」重试。",
    "The save was brought in (": "已导入存档（", " from ": "，来源：",
    "Pick your hunter on the game's Character Select.": "请在游戏的角色选择界面选择猎人。",
    "\n\nThe save you had is kept in save_backups/": "\n\n原存档已备份至 save_backups/",
    "Done. The game restarts and loads the save.": "准备完成，游戏将重启并读取导入的存档。",
    "That save could not be copied. Copy it to the phone's storage and try again.":
        "无法复制该存档。请先把备份复制到手机内部存储，再重试。",
    "Could not copy it: ": "复制失败：",
    'Done: folder "': '导出完成，文件夹为「',
    '". Copy its sdmc folder over Azahar\'s or Citra\'s.': '」。将其中的 sdmc 复制到模拟器对应位置。',
}

SAVE_FOLDER = {
    "SAVE FOLDER": "存档文件夹", "CHOOSE THE SAVE FOLDER": "选择存档文件夹",
    "Keep your save in a folder of your choice: on this device, on its SD card, or in one a sync app shares with your other devices.":
        "为游戏选择常用存档目录，可用内部存储、SD 卡或同步目录。要恢复旧备份，请用「导入存档」。",
    "Keep your save in a folder of your choice: on this device, or in one a sync app shares with your other devices.":
        "为游戏选择常用存档目录，可用本机文件夹或同步目录。要恢复旧备份，请用「导入存档」。",
    "HOW IT WORKS": "迁移说明", "ON TWO DEVICES": "多设备同步",
    "• Your save is copied to the folder before anything changes.\n• If the folder already has a save, you choose which one stays; the other is kept in a copy, in save_backups.\n• The guild cards, event quests and the Palico go with it.\n• The game restarts to use the folder: save first.":
        "• 切换前会复制主存档和已有的追加数据。\n• 如果目标已有存档，请选择要使用的一份。另一份会备份至 save_backups。\n• 游戏会重启，请先保存进度。",
    "• Hunt on one at a time.\n• Let the sync app finish before opening the game on the other.\n• Both share the same three hunters.":
        "• 一次只在一台设备上游玩。\n• 同步完成后再打开另一台设备。\n• 两台设备共用同一份猎人存档。",
    "Now: the game's own folder": "当前：应用内部存档目录", "Now: ": "当前：",
    "Use the game's own folder": "使用应用内部存档目录", "USE THE GAME'S OWN FOLDER": "使用应用内部存档目录",
    "This folder already has a save": "此文件夹已有存档", "THIS FOLDER ALREADY HAS A SAVE": "此文件夹已有存档",
    "Use the folder's": "使用文件夹里的存档", "Use this device's": "使用本机存档", "Use it and restart": "使用并重启",
    "In the folder: ": "文件夹中：", "On this device: ": "本机：", "The one you don't choose is kept in a copy.": "未选择的存档会保留备份。",
    "The one you don't choose is kept in a copy. ": "未选择的存档会保留备份。 ",
    "Your save goes in a folder named MH4G save, made here.": "会在此处创建 MH4G save 文件夹存放存档。",
    "That is your save folder already.": "当前已使用此存档目录。",
    "The files in the save folder stay as they are.": "存档目录中的文件会保留。",
    "The game keeps its save in its own folder again.": "游戏会重新使用应用内部存档目录。",
    "Turn on access to all files and come back. The game only writes in the save folder you choose.": "请授予所有文件访问权限后返回。应用会写入所选存档目录。",
    "That place has no real folder behind it. Use a folder your sync app keeps on the phone.": "此位置不对应本机文件夹。请选择同步应用保存在手机上的目录。",
    "THE SAVE FOLDER WASN'T CHANGED": "未能更换存档目录", "It couldn't be changed: ": "无法更换目录：",
    "Nothing was changed: your save is where it was.": "原存档仍在原目录。",
    "The change could not be prepared. Nothing was changed.": "无法准备新目录，原存档仍在原处。",
    "SAVE FOLDER NOT FOUND": "找不到存档目录", "THE GAME LOST ITS PERMISSION": "存档目录权限已失效",
    "To use your save folder it needs access to all files again.": "请重新授予所有文件访问权限。",
    "THE SAVE FOLDER IS EMPTY": "存档目录为空", "TWO SAVES IN THE FOLDER": "检测到两份存档",
    "THE SAVE IS OPEN ON ANOTHER DEVICE": "另一台设备正在使用存档", "Play anyway": "仍要开始游戏",
    "The save as it is (": "当前存档（", "The other version (": "另一份存档（",
}

EXTRA = {
    "IMPORT DLC AND EVENT QUESTS": "导入 DLC 和活动任务",
    "Bring the event quests and the DLC you already have, from an emulator or a backup of your console.":
        "从日版 MH4G 的模拟器目录或备份中导入已有的活动任务与 DLC。",
    "WHICH FOLDER TO CHOOSE": "选择哪个文件夹",
    "WHAT WILL HAPPEN": "导入范围",
    "The event quests are the files quest1 to quest5 of the game's extra data.\n"
    "• Azahar or Citra: the emulator's folder, the one with sdmc. It brings the quests and the installed DLC.\n"
    "• Checkpoint or JKSM: the backup of the extra data (extdata).\n"
    "• DLC: the folder with its decrypted .cia, or the title's folder (title/0004008c/...).\n"
    "• If they come in a .zip, unzip it first.":
        "• 活动任务：选择含 quest1、quest2 等文件的 extdata/00000000/000011D7/user/，或选择模拟器的 Nintendo 3DS 目录。\n"
        "• DLC：选择包含已解密 DLC .cia 的目录。ZIP 备份需先解压。",
    "• Only the quest files are copied: your hunters, guild cards and Palico stay as they are.\n"
    "• The quest files they replace are kept in a copy, in save_backups.\n"
    "• The DLC is copied into the game's folder and replaces the one there. It has to be decrypted.\n"
    "• The game restarts: save first if you have progress to keep.":
        "• 此页面导入活动任务文件和 DLC。要一起恢复装备套装、道具袋预设与猎人，请用「导入存档」。\n"
        "• 原任务会备份到 save_backups。导入后游戏会重启，请先保存进度。",
    "The app includes no DLC or event quests and downloads none: you bring your own, at your own risk.":
        "请使用自己备份的活动任务和 DLC。",
    "CHOOSE YOUR QUESTS' OR DLC'S FOLDER": "选择活动任务或 DLC 文件夹",
    "Go into the folder with quest1, quest2... or with the DLC's .cia, or choose your emulator's (the one with sdmc).":
        "选择含 quest1、quest2 等文件或已解密 DLC .cia 的文件夹，也可选择模拟器的 Nintendo 3DS 目录。",
    "Checking the folder...": "正在检查文件夹…", "Copying the DLC...": "正在复制 DLC…",
    "Copying the DLC... ": "正在复制 DLC… ", "Going on copies them and restarts the game.": "继续后会复制文件并重启游戏。",
    "Import and restart": "导入并重启", " quest file found": " 个任务文件", " quest files found": " 个任务文件",
    "There are no MH4G event quests or DLC in that folder. Choose the one with quest1, quest2... or the DLC's .cia, or your emulator's (the one with sdmc).":
        "没有在此目录找到日版活动任务或 DLC。请选择包含任务文件、DLC .cia 或模拟器存档目录的位置。",
    "Those quests are from a different region. Choose quests for your game's region.": "活动任务地区不匹配，请选择日版 MH4G 的任务文件。",
    "That DLC is from a different region. Choose DLC for your game's region.": "DLC 地区不匹配，请选择日版 MH4G 的文件。",
    "The game has no extra data yet: start playing and save once, then import them again.":
        "游戏尚未生成追加数据。请先进入游戏保存一次，再导入活动任务。",
    "The DLC was copied: the game uses it from its next start.": "DLC 已复制，下次启动游戏时生效。",
    "The DLC could not be copied (": "无法复制 DLC（", "). Nothing was changed.": "）。原数据已保留。",
    "There is no room for the DLC (": "存储空间不足，无法导入 DLC（",
    " MB). Free some space and try again.": " MB）。请清理空间后重试。",
    "Those are the quests the game already uses.": "游戏正在使用这些任务文件。",
    "That is the DLC the game already uses.": "游戏正在使用这份 DLC。",
    "Nothing was changed.": "原数据已保留。",
    " Nothing was copied.": " 未复制文件。",
    "The quests could not be copied. Copy them to the phone's storage and try again. ":
        "无法复制活动任务。请先复制到手机内部存储，再重试。",
}

SCREENS = {
    "GameFolderActivity": GAME,
    "FolderBrowser": PICKER,
    "BuilderActivity": BUILD,
    "BuilderText": BUILD,
    "BuilderService": BUILD,
    "Dump": DUMP,
    "SaveActivity": SAVE,
    "SaveFolderActivity": SAVE_FOLDER,
    "ExtraImportActivity": EXTRA,
    "DlcImport": EXTRA,
}

REQUIRED = {
    "GameFolderActivity": ("GAME FILES", "Build on this phone", "THE FOLDER MUST LOOK LIKE THIS"),
    "FolderBrowser": ("Use this folder",),
    "BuilderActivity": ("BUILD THE GAME CODE", "Go on"),
    "BuilderText": ("Read your game files", "Translate the game's code", "Compile"),
    "SaveActivity": ("IMPORT SAVE", "Choose where to bring the save from. The current one is kept in save_backups before it is replaced."),
    "SaveFolderActivity": ("SAVE FOLDER",),
    "ExtraImportActivity": ("IMPORT DLC AND EVENT QUESTS", "WHICH FOLDER TO CHOOSE"),
}


def patch_chinese_ui(port: Path, literal_pattern) -> None:
    """Localize English UI literals, including in-app errors. Keep Spanish and internal keys."""
    for component, translations in SCREENS.items():
        path = port / (component + ".smali")
        seen = set()

        def replace(match):
            # Baksmali escapes the single quote as well as the double quote.
            key = json.loads('"' + match[2].replace(r"\'", "'") + '"')
            replacement = translations.get(key, COMMON.get(key))
            if replacement is None:
                return match[0]
            seen.add(key)
            return match[1] + json.dumps(replacement, ensure_ascii=False)

        original = path.read_text(encoding="utf-8")
        revised = literal_pattern.sub(replace, original)
        missing = set(REQUIRED.get(component, ())) - seen
        if missing:
            raise ValueError(f"Missing Gear localization targets in {component}: {sorted(missing)}")
        if revised != original:
            path.write_text(revised, encoding="utf-8", newline="\n")

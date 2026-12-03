# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#补齐原生设置跳转界面的中文
"""Translate Android settings screens stored in the v36 primary DEX."""
import json
import re

COMMON = {
    "Back": "返回",
    "Back to the game": "返回游戏",
    "Cancel": "取消",
    "Choose a folder": "选择文件夹",
    "Choose a picture": "选择图片",
    "Close": "关闭",
    "Copying…": "正在复制…",
    "Could not copy it: ": "复制失败：",
    "Done: ": "已完成：",
    "Folder: ": "文件夹：",
    "Phone storage": "手机存储",
    "Preparing…": "正在准备…",
    "Remove": "移除",
    "SD card": "SD 卡",
    "There is no app to choose files with.": "找不到文件选择器。",
}
SCREENS = {
    "ProfileZipActivity": {
        "IMPORT A PROFILE": "导入按键布局",
        "EXPORT A PROFILE": "导出按键布局",
        "Choose a .zip": "选择 ZIP",
        "Choose a .zip made with Export. It is copied into the app, and the profile goes into the slot you chose, with its pictures and combined buttons.": "选择导出的 ZIP。布局、图片和组合键会导入到选定栏位。",
        "Choose a folder and the .zip with the profile, its pictures and its combined buttons is copied there. Import puts it in another slot, or on another phone or PC.": "选择保存目录。导出的 ZIP 包含布局、图片和组合键，可导入其他栏位或设备。",
        "The profile's .zip couldn't be made.": "无法生成布局 ZIP。",
    },
    "PicturesActivity": {
        "Add pictures": "添加图片",
        "BUTTON PICTURES": "按键图片",
        "CHOOSE A PICTURE": "选择图片",
        "It couldn't be removed.": "无法移除图片。",
        "It couldn't be done: ": "操作失败：",
        "Pictures of your own for the touch buttons: PNG, JPG or WebP. Each one is copied, at most 256 pixels a side, into the layout profiles' folder; then pick it in the layout editor with Picture. What you add is your own responsibility.": "支持 PNG、JPG 或 WebP，导入时每边最多保留 256 像素。导入后在按键布局编辑器的「图片」中选择。",
    },
    "DriverActivity": {
        "GPU DRIVER": "GPU 驱动",
        "Installing the driver…": "正在安装驱动…",
    },
    "ShortcutActivity": {
        "SHORTCUT WITH YOUR IMAGE": "自定义主屏幕快捷方式",
        "NAME": "名称",
        "Add to home screen": "添加到主屏幕",
        "This phone has no file picker.": "找不到文件选择器。",
        "The app's start screen was not found.": "找不到应用启动界面。",
        "Done: the shortcut on your home screen now has this picture and name.": "快捷方式已使用选定的图片和名称。",
        "Your home screen asks you to confirm where it goes.": "请在主屏幕确认快捷方式位置。",
        "Your home screen didn't accept it.": "无法添加主屏幕快捷方式。",
        "It couldn't be done now. Try again in a moment.": "暂时无法添加，请稍后重试。",
        "Your home screen doesn't accept shortcuts from apps.": "当前桌面不支持由应用添加快捷方式。",
        "That picture could not be opened. Try another one (PNG or JPG).": "无法打开这张图片，请换一张 PNG 或 JPG。",
        "This is how it will look. Pick the name and tap Add to home screen.": "预览如上。输入名称后，点「添加到主屏幕」。",
        "A shortcut to the game on your home screen, with the picture and the name you want.": "用选定的图片和名称，在主屏幕创建游戏快捷方式。",
    },
    "LogShareActivity": {
        "Share log": "分享日志",
        "The game stopped because of an error": "游戏因错误而关闭",
        "The log says what happened and on which phone: its model and system, the memory, the battery and the heat, the network's kind (Wi-Fi or mobile data, never its name), the app's settings and mods, and the last sessions. You can send it to whoever is helping you: the list of apps opens and you choose where it goes. Your save, accounts, e-mail and location are not in it, but it can hold your local network address if you played over LAN.": "日志包含设备型号、系统、内存、电池、温度、网络类型、应用设置、模组和近期会话。选择应用后可分享给协助排查的人。日志不含存档、账号、电子邮件或位置，局域网联机时可能包含本地网络地址。",
        "The code library was made with another build of the code mod that makes the program bigger (as Heavenfall does): the mod or its options changed. Make the library again with the mods that are on, or go back to the mods of the last start that worked.": "当前代码模组或其选项与构建游戏库时不同。请按当前模组重新构建，或恢复上次能启动的模组。",
        "The code library doesn't match the game's code with the code mods that are on (the ones with an exefs folder). Build the library again with those mods (Build the game code, below: it is made on this phone and takes a while), or go back to the mods of the last start that worked.": "当前游戏代码与游戏库不匹配。请用已启用的代码模组重新构建，或恢复上次能启动的配置。",
        "A code mod brings an exheader.bin that doesn't go with the game or with its own code.bin (another game or region, or files of two builds of the mod). Build the mod again from your game, go back to the mods of the last start that worked, or turn the code mods off.": "模组的 exheader.bin 与游戏或对应的 code.bin 不匹配。请重新制作模组，或恢复上次能启动的配置。",
        "A code mod changed the game's program in a way this port can't load: it is made for the emulators. Go back to the mods of the last start that worked, or turn the code mods off.": "该代码模组无法在移植版中加载。请恢复上次能启动的配置，或关闭代码模组。",
        "The code library was made with another version of the tool (or by someone else). Build it again with this version (Build the game code, below, on this phone; or this version's tool on a PC, with the .so and the .id together), and don't use a library someone else made.": "游戏库由其他版本的工具构建。请用当前版本在手机或电脑上重新构建，或导入兼容的 SO。",
        "The code library and the .id beside it come from different builds. Copy both files of the same build together, made with the tool of this version.": "SO 与配套 .id 来自不同构建。请使用同一次兼容构建生成的文件。",
        "This session ran a GPU driver of your own (": "此会话使用了自定义 GPU 驱动（",
        "Back to the mods of the last start": "恢复上次启动时的模组",
        "Turn the code mods off": "关闭代码模组",
        "Build the game code": "创建 SO",
    },
    "LicensesActivity": {
        "LICENSES": "许可证",
        "Licenses": "许可证",
        "Additional terms": "附加条款",
        "The app": "本应用",
        "Third-party software": "第三方软件",
    },
    "ImportActivity": {
        "MODS": "模组",
        "Copying the mod…": "正在复制模组…",
    },
}
LITERAL = re.compile(r'(?m)^(\s*const-string(?:/jumbo)? [vp]\d+, )"((?:[^"\\]|\\.)*)"')


def localize(port):
    for name, translations in SCREENS.items():
        path = port / (name + ".smali")

        def replace(match):
            key = json.loads('"' + match[2].replace(r"\'", "'") + '"')
            value = translations.get(key, COMMON.get(key))
            return match[0] if value is None else match[1] + json.dumps(value, ensure_ascii=False)

        text = path.read_text(encoding="utf-8")
        revised = LITERAL.sub(replace, text)
        if revised != text:
            path.write_text(revised, encoding="utf-8")

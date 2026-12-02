# MH4G Gear

这是日版《怪物猎人 4G》1.2 汉化更新的非官方 Android 适配，适用于 ARM64 手机。[下载最新版 APK](https://github.com/LeoFYF/mh4g-gear/releases/latest)

## 安装和启动游戏

1. 下载并安装 APK。准备自己已解密的日版游戏本体（.cci）和对应的 1.2 汉化更新（.cia）。
2. **从个人备份下载与你的游戏和 APK 版本兼容的 .so 和 .id**，将它们与游戏本体、补丁一起放进**同一个目录**。

   ```text
   MH4G/
   ├── MH4G-JPN.cci
   ├── MH4G-JPN-1.2-zh.cia
   ├── libmh4g_code_native.so
   └── libmh4g_code_native.id
   ```

3. 打开应用，点 **选择文件夹 → 使用此文件夹**，选上面的 `MH4G` 目录。显示 **游戏库已就绪** 后，点 **开始游戏**。

首次使用、手头还没有这两个文件时，先把本体和补丁放在同一个目录，在应用里选该目录，再点 **在本机构建**。构建会生成配套的 .so 和 .id。公开发布页提供 APK，游戏库由你从自己的游戏副本构建。以后换手机时，可以把这两个文件一起备份和恢复，直接用兼容的游戏库。

## 导入存档

**推荐选一份同时包含主存档和额外存档的日版备份。** 主存档包括猎人和进度。额外存档包括装备套装、道具袋预设和已下载的活动任务等。

在 **设置 → 系统 → 你的游戏 → 导入存档 → 选择文件夹** 中，选择能同时找到两类数据的上层目录，例如下面的 `Nintendo 3DS`。`<ID0>`、`<ID1>` 沿用原备份中的文件夹名。

```text
Nintendo 3DS/
└── <ID0>/<ID1>/
    ├── title/00040000/0011d700/data/00000001/  主存档（system、user1 等）
    └── extdata/00000000/000011D7/user/         额外存档
```

手头只有主存档时，也可以直接选择含有 `system` 和 `user1` 等文件的 `00000001`。要恢复额外存档，选包含两者的上层目录。只恢复活动任务时，可以用 **系统 → 你的游戏 → 导入 DLC 和活动任务**。

## 这次适配的内容

- 支持日版 MH4G 1.2 汉化更新、日版主存档和额外存档。启动器、构建和存档导入有中文说明，游戏内主要设置为简体中文。
- 移植 4U 的菜单触控与上下屏联动。装备箱、任务柜台和任务板等场景会显示菜单方向键。单屏模式下可以点选投到上屏的任务选项，联机集会所的「玩家一览」可按需打开。
- 支持滑屏转视角和拖动道具栏切换道具。修正太刀出鞘时，摇杆推过外圈误触气刃斩的问题。
- 适配 4U 的帧同步，以及伤害数字、怪物血条、动态模糊开关、一键采集和剥取、缩短任务结算等待。手机构建支持继续和复用已有缓存。
- 恢复原有桌面图标。公开发布页与私有发布页共用同一个 APK。

## 致谢与许可证

运行时和 Android 应用源自 khorne-hub 的 **MH4U for Android and PC**。本项目是面向日版 MH4G 的非官方适配。[上游项目与原版说明](https://github.com/khorne-hub/4u-native) · [本项目源码与问题反馈](https://github.com/LeoFYF/mh4g-gear)

上游使用 GNU GPL 第 3 版或更新版本。第三方组件各自沿用原许可证。[许可证](LICENSE) · [上游附加条款](ADDITIONAL-TERMS) · [第三方声明](THIRD_PARTY_NOTICES)

<details>
<summary>上游致谢与许可证原文</summary>

## Credits

- The game's recompiler and the native runtime come from [MH4UltimateDC](https://github.com/CompaLarios18/MH4UltimateDC)
  by CompaLarios18 and its contributors.
- Parts of the runtime are derived from [Azahar](https://github.com/azahar-emu/azahar) and Citra.
- From the same author: [MHGU for Android and PC](https://github.com/khorne-hub/gu-native), Monster Hunter Generations
  Ultimate recompiled for Android and Windows the same way. Parts of the PC version (its stats readout, its zip reader and
  Discord Rich Presence) follow MHGU for PC's.
- The single-screen mod is [jM5557's](https://github.com/jM5557/mh4u-single-screen-mod), and is not part of this project.
- Contributed to development:
  - tabarong
  - Klark231
  - Alfonso Matador
  - popzol
  - BlitzWOLF
  - jM5557
- Single-screen mode places the menus where [Heavenfall](https://github.com/popzol/4u-heavenfall-mod-beta)'s
  single-screen mode puts them, by popzol and BlitzWOLF (GPL-3.0), without Heavenfall's changes to the game.
- The app's builder, which makes the game's code on the phone, downloads Python ([python.org](https://www.python.org), PSF
  License) and [Zig](https://ziglang.org) (MIT; with LLVM, Apache 2.0 with LLVM exceptions) the first time it runs; their
  licenses are in the app's **Licenses** too.
- The libraries this project uses, with their licenses, are listed in [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES). Their
  licenses are also in the app: gear, **Credits & Licenses**, **Licenses**.

## License

MH4U for Android and PC is free software under the [GNU General Public License, version 3](LICENSE) or (at your option) any later
version, like the MH4UltimateDC runtime it builds on. The third-party parts keep their own licenses.

The code by khorne-hub carries [additional terms](ADDITIONAL-TERMS), which section 7 of the GPL allows. Whoever shares the
app, changed or not, must:

- keep the author's credits: the ones the app shows when it opens, its **Credits & Licenses** page, and this file's
  **Credits** and **License** sections;
- mark a changed version as changed, and not present it as the official one;
- give, with the app, its license and its complete source code, as the GPL requires.

</details>

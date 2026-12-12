<!-- AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#更新 v37 使用与构建说明 -->
<!-- AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#FIX#更新 v46 游戏库兼容与 APK 构建说明 -->
# MH4G Gear

这是日版《怪物猎人 4G》1.2 汉化更新的非官方 Android 适配，适用于 ARM64 手机。[下载最新版 APK](https://github.com/LeoFYF/mh4g-gear/releases/latest)

## 安装和启动游戏

1. 下载并安装 APK。已安装 v36 时可覆盖升级。
2. 在启动器分别点 **导入游戏本体** 和 **导入补丁**，选择自己已解密的日版游戏本体（.3ds 或 .cci）和对应的 1.2 汉化更新（.cia）。
3. 点 **导入游戏库** 选已有的兼容游戏库，或点 **创建游戏库** 在手机上生成 `libmh4g_code_native.so` 和 `.id`。游戏库就绪后点 **开始游戏**。

## 存档、材质与金手指

- **存档管理**可以分别更改、复制主存档和副存档的路径。默认目录为游戏目录下的 `title` 和 `extitle`，可从模拟器的 `title` 和 `extdata` 备份导入。默认目录含旧层级或其他文件时，应用会复制可识别的存档到同级专用目录，并保留原来的文件。
- **自定义材质**管理页可打开目录、复制路径或更换目录。
- **编辑金手指文本**直接打开文本编辑器，下一行的 **新建金手指** 打开创建表单。保存后直接刷新游戏内列表。每条金手指开关左侧可以修改变量。赋值时可查看该条注释，`xxyymm` 会分别要求填写两位十六进制值。普通数据类金手指开启并保存设置后即生效，修改游戏指令的部分需要用代码模组重新生成游戏库。手机上的构建器可复用之前保留且仍适用的编译产物。
- **设置 → 系统 → 手动检查更新** 位于自动更新开关下方，会立即查询本项目的 GitHub Releases。[查看发布](https://github.com/LeoFYF/mh4g-gear/releases)

## 这次适配的内容

- 支持日版 MH4G 1.2 汉化更新、日版主存档和额外存档。启动器、构建和存档导入有中文说明，游戏内主要设置为简体中文。
- 移植 4U 的菜单触控与上下屏联动。装备箱、任务柜台和任务板等场景会显示菜单方向键。单屏模式下可以点选投到上屏的任务选项，联机集会所的「玩家一览」可按需打开。
- 支持滑屏转视角和拖动道具栏切换道具。修正太刀出鞘时，摇杆推过外圈误触气刃斩的问题。
- 适配 4U 的帧同步，以及伤害数字、怪物血条、动态模糊开关、一键采集和剥取、缩短任务结算等待。手机构建支持继续和复用已有缓存。
- 保留原有桌面图标。
- v38 在单屏标题画面的上屏直接绘制 `ver 1.2`。

## 日版 1.2 指令模组

把原地替换指令的 `code.ips` 放进模组的 `exefs` 目录。启用并保存模组后，首次选择这个组合需要点「创建游戏库」，选「设置中启用的模组」。已有编译缓存时，只重编内容变化的代码块，再链接游戏库。之后切回同一组合，保存设置并重启即可自动加载已构建缓存。更换本体、补丁、模组内容或加载顺序会使用对应的新组合。此模式支持原指令范围内的原地替换，代码扩展、程序替换和改跳转目标的补丁不在支持范围内。

## 直接使用会修改指令的金手指

使用 v45 或更新版本生成的日版 1.2 游戏库，在金手指页粘贴原始 Gateway 码，打开开关并保存。应用保留原码的条件判断，执行到受影响的函数时会转到 ARM 解释器，可以执行金手指写入的新例程。v44 或更早版本生成的游戏库仍可加载，如需使用这类金手指，请用 v45 或更新版本为所用的组合生成一次游戏库。若金手指只写入补丁且没有恢复指令，关闭后重启游戏即可恢复原版内存。

## 从源码复现 v46 APK

向 `mh4g` 分支提交 Android 更新时，提高 `scripts/upgrade_gear_imports.py` 中的 `APK_VERSION_CODE`，并在 `android/app/src/main/assets/gear-release-notes.json` 添加该版本的更新说明。APK 内的更新记录和 GitHub Release 使用同一份说明。GitHub Actions 会签名并校验 APK，然后将安装包和 SHA-256 校验文件发布为最新版本。

在源码根目录运行下方命令。以 [v36 APK](https://github.com/LeoFYF/mh4g-gear/releases/tag/v1.0.2-mh4g.36) 为打包输入，从 [上游 MH4U Android 1.0.2.5 APK](https://github.com/khorne-hub/4u-native/releases/tag/v1.0.2.5) 提取包含顶点缓存的宿主。构建需要 Python（`fonttools==4.62.1`）、Java 21、Apktool 2.11.1、Android SDK 36、Build Tools 36.1.0、Android NDK r27 的 LLVM 和 [Noto Sans SC 可变字体](https://github.com/google/fonts/blob/a85815a42757630ce188fdad368c2dfc444d4773/ofl/notosanssc/NotoSansSC%5Bwght%5D.ttf)。

```sh
python scripts/upgrade_gear_imports.py MH4G-Gear-v36.apk MH4G-Gear-v46-unsigned.apk \
  --apktool apktool.jar --upstream-apk MH4U-1.0.2.5.apk --font NotoSansSC.ttf \
  --android-jar "$ANDROID_HOME/platforms/android-36/android.jar" \
  --d8 "$ANDROID_HOME/build-tools/36.1.0/lib/d8.jar" --llvm-bin /path/to/ndk/llvm/bin
```

构建脚本会核对 v36 输入包和上游宿主的 SHA-256，并检查游戏库识别 ID。要安装自己构建的包，先用 `zipalign -P 16 -f 4` 对齐，再用 `apksigner` 签名。

## 配置更新镜像

应用默认向本项目的 GitHub Releases 检查版本。「下载 APK」打开所选版本的安装包链接。自动检查只显示提示，下载由玩家确认。

维护者可以将正式发布工作流签名的 APK 原样同步到自己控制的 HTTPS 站点，再将更新清单的完整地址写入应用的 `mh4u-app.ini`，放在已有的 `[Interface]` 段，键名为 `UpdateSource`。清单使用 GitHub Release 对应的字段 `tag_name` 和 `assets`。每个安装包条目需要 `name` 和 `browser_download_url`，文件名采用该版本的 `MH4G-Gear-v<版本号>.apk`。清单和 APK 使用同一 HTTPS 主机和端口。

先核对镜像 APK 的 SHA-256 和正式签名，再更新清单。清单与 APK 应允许匿名访问，并由该站点直接返回，供维护者从中国大陆网络核对。清空 `UpdateSource` 后会使用 GitHub。

## 调整屏幕位置和大小

进入「操作 → 调整按键位置和 HUD」。拖动屏幕角上的箭头改变位置，拖动加号改变大小，点「保存」应用。取消会恢复本次打开编辑器前的布局。关闭单屏后，默认使用左右双屏，主画面在左，下屏在右下，两个屏幕可以分别调整。单屏模式只调整叠加的下屏。

狩猎时显示在主画面上的地图沿用 HUD 编辑器的移动和缩放。「操作 → 屏幕按键」里可隐藏设置键，之后可用 Android 返回键或手柄 START + SELECT 打开设置。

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

# 交接：MH4G PC 版「公会任务列表搬到上屏」（未完成，已回滚）

仓库 LeoFYF/mh4g-gear，分支 `claude/project-thread-pb3z7z`（基于 `claude/project-thread-mxt093` 的 089dbab）。
用户电脑的构建目录 `H:\MONSTER_HUNTER\MH4G\_gear_build\src`，本地分支 `local/menu-mouse+compass`（只在用户电脑上，不推送）；部署目录 `D:\MONSTER_HUNTER\MH4G\MH4UGPC\MH4G`（只替换 MH4G.exe）。构建命令见 `H:\...\_gear_build\build_exe86.log` 到 `build_exe89.log`。

## 1. 需求（用户原话，2026-12-17）

- 「这里工会任务没有搬到上屏」：单屏模式下，公会任务情报画面里下屏的任务列表（页签「已登录的任务 / 临时任务」、6 行任务、左右翻页箭头、右侧四个按钮「删除 / 全选 / 作者显示 / 任务登录」）应该和其它菜单一样显示在上屏。
- 「全选」和「作者显示」加按键映射，键位由开发者定，**键盘和鼠标的这两个键都不允许在设置里更改**（写死，不进 Keybinds 列表）。手柄也要有。

## 2. 现状（回滚后）

- 列表仍在下屏（和最初一样）。下屏复制到上屏的做法已取消。
- 保留了按键（用户没有单独反馈按键是否好用）：
  - 全选 = 键盘 **Z** / 手柄 **ZL**；作者显示 = 键盘 **C** / 手柄 **ZR**。
  - 只在列表显示时生效；生效时这些键不传给游戏、也不触发其它绑定。实现方式是点下屏按钮中心：全选 (290,116)、作者显示 (290,151)（触摸屏 320×240 坐标，按钮 56×34，取自 1.2 布局 `ui532_all_check` / `ui532_mk_00`）。
  - 代码：`app_native/pc/pc_input.cpp`（`kGuildQuestKeys`、`pc_guild_quests_shown`、`pc_guild_quest_key`、`pc_guild_quest_pressed`），`app_native/controls.cpp`（`guild_quest_code`、`compass::trigger` 开头 ZL/ZR、`compass_trigger_ours`）。
  - 判断列表是否显示：`OneScreen::GuildListShown()`（`onescreen.cpp` 每帧读 ui532 组的 shown 标志，小屏关着也有效）或上一帧画过的组里有 `ui532_kyotsu`。
- 已删除旧的 `HELD_QUESTS` 上屏放置（cc30f63 加的，从来没生效过，见下）。

## 3. 布局资料（MH4G 1.2 汉化补丁 `core_lobby.arc` 里的 `lyt\lobby\ui532`）

根组与名字哈希（`zlib.crc32(name) ^ 0xFFFFFFFF`）：

| 组 | 哈希 | 内容 |
|---|---|---|
| ui532_BG | C540420F | 背景 |
| ui532_toroku_p | EE563E23 | 「已登录的任务」页签面板 |
| ui532_hozon_p | 0A208193 | 「临时任务」页签面板 |
| ui532_box | ABB44C97 | 6 个勾选框 |
| ui532_hozonquest | B2EA78ED | 任务行 |
| ui532_kyotsu | 1A78EA84 | 箭头、四个按钮（del / all_check / mk / reg）、标题 |
| ui532_sel | 5665B927 | 光标 |
| ui532_boundary_00/01/02 | A3678FBD / D460BF2B / 4D69EE91 | 触摸判定区 |

上屏对应的信息面板：`ui510_levelquest_info`（FD8508E7，公会任务情报）。Heavenfall 表（`mh4n/config/onescreen.json` 的 `guild_quests` 屏）本来就有把 ui532 放上屏左边 0.64 倍、ui510 面板放右边 0.72 倍的规则。

游戏代码里（code.bin 解压后，基址 0x100000）：
- 布局名表 0x00ede2f8，ui532 是第 31 项；`lyt\lobby\ui532` 字符串 0x00e8b64c。
- ui532 组表 0x00de49f4（10 项，每项 12 字节：哈希、u32 标志 0x80010000、float 22.0），由菜单构造 0x0058d204 用 0x00570dd8 绑定到组指针数组 0x0106fd70。
- **0x005e9ac8**：把 0x0106fd70 里 10 个 ui532 组的屏幕位（组 +0x44 的 bit 14-17）写成 `[sMhLayout 0x01037ea0] + 0x24a`，同时 +0x42 = 3、把组挂进 +0x40 的脏表。调用者：0x005d045c（函数 0x005d03c4，由 0x005eec2c 跳转）、0x005d0738（0x005d065c）、0x005d0778（0x005d075c）、0x005d3228（0x005d3110）、0x005d36bc（0x005d36a0）。没确认哪个是每帧调用。
- 其它写屏幕位的函数（`bic rX, rX, #0x3c000`）共约 30 个，例如 0x00570dd8、0x00b8105c（用 +0x249）、0x00aecbb8 / 0x00aed82c（uLayout 用布局的 +0x15c）、0x005942ac（加载布局时，用 +0x24a）。

## 4. 已尝试的方法

### 4.1 改组的屏幕位（单屏模式的通常做法）——不生效

`onescreen.cpp` 在游戏帧开始前（`JapaneseFrame` → `OneScreen::Frame`）把组的屏幕位写成 0（上屏），画的时候用投影把它缩放移动。其它菜单这样都行。

ui532 不行。用户在该画面按 F8（`menu_dump_30.txt` / `31.txt`，拷在 `H:\MONSTER_HUNTER\MH4G\_gear_build\pb3z7z\`）：ui532 的 5 个组都显示 `screen 7 (touch)`，`a touch-screen group`（说明 onescreen 写过上屏），`OneScreen move none`。也就是我们写的值在游戏帧里、画之前被改回了 7。最可能的原因是第 3 节的 0x005e9ac8 这一类代码。

另外，旧代码（cc30f63）对这些组 `continue` 跳过了表的名字记录，导致 Heavenfall 的 `guild_quests` 屏规则永远不成立（`shown[]` 里没有 ui532_hozonquest）。即使修好这点，也会撞上同一个问题。

### 4.2 把下屏画面截到上屏（PC 端贴图）——已回滚

做法（提交 966086e、338aecc、c1d25db、b5cea28）：
- 把触摸屏图像的 (0,38)-(320,205) 缩到 0.72 倍，画在上屏左边 (4,60)-(234,180)。用 SDL 直接画在游戏画面之上，和城镇按钮、狩猎 HUD 的做法一样（`pc_main.cpp` 的 `shared_screens_draw_part`）。
- 鼠标点这块等于用触控笔点下屏对应位置（`menu_mouse_top_click` 里构造一个 `ProjectedTouch`）。
- `ui510_levelquest_info` 缩到 0.72 倍，左边缘放到 x=238，和列表并排。
- 小屏关着时游戏不画下屏（`g_touch_mode` 1），所以列表显示期间强制每帧画下屏（mode 0）。

用户测试结果：列表显示和点击可以；但**删除时游戏在上屏中间弹出的黑色说明框（带 ◎）被贴图盖住**。贴图画在游戏整幅画面之上，游戏自己后来画的任何上屏框都会被它盖住。
- 第一次修：「是 / 否」框（ui006 按钮类型 3/6，`PSEUDO_PROMPT` 的判断）出现时隐藏贴图。没用，因为先弹出的不是是/否框。
- 第二次修：列表显示期间，只要有别的上屏组（排除 ui510、ui006、ui036_yazi00、ui411_ticket_0、ui014）的可见范围和贴图区域重叠，就隐藏贴图。用户说还是不对（没给细节）。可能原因：那个黑框所在的组的可见范围没算对（`GroupExtent` 依赖上一帧的位置），或者它是 ui013_assign 这类常驻组，平时范围不在这里。日志应有 `one screen: over the guild quest list's picture: group ...` 行，但没来得及看。
- 用户决定回滚这条路。

## 5. 可以考虑的方向

1. **找到每帧写回屏幕位的代码并让它写上屏**：确认 0x005e9ac8 的哪个调用者每帧运行（比如在用户电脑上的调试版里给 `[sMhLayout]+0x24a` 和这 10 个组的 +0x44 加写入断点）。游戏库只有 9 个钩子，不能加新钩子（会改变库 id，绝对不能关闭库 id 校验）。可以看看 `mh4g_patch_in` / 指令补丁机制能不能在不改库 id 的前提下改这几处。
2. **在游戏帧之后、画之前重写屏幕位**：先确认 `JapaneseFrame` 的 `original` 里 update 和 draw 的先后顺序（draw list 在哪一步根据屏幕位分屏）。如果有「update 之后、分屏之前」的时机能用现有钩子拿到，就能每帧再写一次。
3. **临时改 ui532 布局对象的屏幕（uLayout +0x15c）**：风险是触摸判定可能依赖它，要实测。
4. 继续贴图方案的话，要先拿到删除流程每一步的 F8 记录（黑色说明框出现时、是/否框出现时），找到准确的组，再决定隐藏条件。

## 6. 相关文件

- `mh4n/port/src/onescreen.cpp`：`HELD_QUESTS`、`GuildListShown`。
- `app_native/pc/pc_input.cpp` / `.h`、`app_native/controls.cpp`：按键。
- 贴图方案的完整代码看提交 b5cea28（`app_native/touch.cpp` 的 `guild_list_*`、`draw_guild_list_keys`，`pc_main.cpp`，`onescreen.cpp` 的 `GUILD_SHEET` / `PromptOpen`）。
- 解析工具：`mh4n/tools/onescreen_table.py`（`arc_layouts` / `parse_layout`）、`mh4n/tools/blz.py`（解压 code.bin）。补丁 CIA 的 RomFS 里有 `data/core_lobby.arc` 等（`H:\MONSTER_HUNTER\MH4G\MH4G1.2汉化升级补丁（已解密）.cia`）。

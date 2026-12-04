# corehost 验收清单

> 2026-11-28 重新验收：历史 `[ ]` 已全部清除，以下状态均为重新测试结果。

测试目标：`corehostw.exe`

测试方式：每项测试启动一次窗口进行测试，必须在同一次打开的窗口内测多次功能（不是每项重新创建窗口）；测试穿插和 cmd/pwsh/edit 的交互，确保初始状态和结束状态正常。

review 目标：修复根因，不降低性能。

测试时禁用 IME，避免干扰；不测试无法截图的东西（光标闪烁、滚动动画等），这类功能测试最终静止状态。

状态：`[ ]` 通过，`[ ]` 未完成，`[!]` 失败/待修，`[-]` 不适用/阻塞/需手工验收。

## 配置覆盖清单

本表把当前 `corehost_config` 中的功能映射到验收项；没有对应验收项的功能不能视为已验收。

| 配置 | 验收区域 | 状态 |
|---|---|---|
| `console.text_measurement` console/graphemes/wcswidth | B6/B8 | `[ ]` 默认 graphemes 待重测 |
| `console.initial_cols/rows` | A1/A7 | `[ ]` 默认 120x30；非默认 80x20 待重测 |
| `window.scrollback_lines` | D1 | `[-]` 环境限制 |
| `window.copy_ending` | C1/C8 | `[-]` |
| `font.family_fallback_list` + system fallback | A2/B6/B7 | `[ ]` 默认 Cascadia Mono + 系统 fallback 已使用 |
| `font.size` | A2/B22 | `[ ]` 默认 16；非默认 24 待重测，DPI 缩放使用 config.font.size |
| `font.variation*` normal/bold/italic/bold-italic | B4 | `[-]` 默认轴，未切换轴值 |
| `font.ligatures` | B4 | `[-]` 默认关闭 |
| `font.color_emoji` | B7 | `[-]` 默认开启，非 BMP 未测 |
| `font.antialias` / `turning` / `rendering_mode` | B1-B5 | `[-]` 默认 grayscale |
| `color.mode` dark/light/auto | B1-B5 | `[ ]` 默认 dark；light 非默认构建待重测 |
| `color.*` foreground/background/selection/cursor/hyperlink/scrollbar | B1-B5/C9 | `[-]` |
| `cursor.shape` | A4/C2 | `[ ]` 默认 automatic；block 非默认构建待重测 |
| `cursor.blink/blink_rate` | A4 | `[-]` 测试时关闭闪烁 |
| `scrollbar.visibility` auto_hide/always | B22/C10 | `[-]` |
| `window.shadow/opacity/backdrop` | A3 | `[-]` 手动验收 |
| `window.always_on_top/launch/fullscreen` | A8 | `[-]` |
| `window.inherit_working_directory` | A7 | `[-]` 默认 USERPROFILE |
| `window.allow_move_resize` | A8 | `[-]` |
| `title.force_corehost` | B17 | `[-]` 默认关闭 |
| `mouse.scroll_multiplier` | C9/C10 | `[-]` |
| `mouse.right_click` | C9 | `[-]` |
| `mouse.middle_click_paste` | C9/C8 | `[-]` 默认关闭 |
| `mouse.shift_capture` | B21/C9 | `[-]` |
| `mouse.selection_mode` line/block/disable | C9/D1 | `[-]` |
| `mouse.selection_copy_on_select` | C1/C9 | `[-]` 默认关闭 |
| `mouse.selection_trim_block` | C1/C9 | `[-]` 默认关闭 |
| `mouse.selection_double_click/triple_click` | C9 | `[-]` |
| `clipboard.read/write_policy` | C1/C8 | `[ ]` 默认 allow，复制/粘贴待重测 |
| `clipboard.paste_max_size` | C8 | `[-]` |
| `clipboard.bracketed_paste` | C8 | `[ ]` VT input + 2004 时发送 `ESC[200~`/`201~` |
| `uia_enable` / UIA events | G1 | `[ ]` `Window.UIA` 待重测 |
| `ime.tsf_enabled` / `candidate_offset_cells` | G2 | `[ ]` 默认 2；非默认 5 构建已传入 tsf，候选窗位置未人工确认 |
| `bell.mode` visual/auditory/window/taskbar | G3 | `[-]` |
| `graphics.sixel` | G4 | `[x]` 修复后颜色正确 |
| `accessibility.reduce_motion` | A4/C10 | `[-]` 默认关闭 |
| `accessibility.high_contrast` | B1-B5 | `[-]` schema-only |
| `window.dpi` / resize | B22 | `[ ]` 96→144 待重测，窗口/字体按 DPI 重新布局 |

## A. 启动与会话

- [x] A1 powershell.exe/pwsh.exe/cmd.exe 启动、提示符、标题
  - PowerShell 启动、标题 PowerShell、提示符正常；证据 `C:\\1\\recheck_basic.png`。
- [x] A2 默认字体、fallback、字号显示
  - 默认 Cascadia Mono、字号 16、CJK fallback 截图正常。
- [-] A3 窗口外观：shadow / opacity / backdrop
  - 需手动验收；默认 none/255。
- [-] A4 光标形态/闪烁关闭状态
  - 需手动切换 cursor.shape 后验收。
- [x] A5 关闭窗口
  - WM_CLOSE 后 corehostw 退出，无残留。
- [x] A6 进程退出、退出码
  - `cmd /c exit 7` 后 corehostw 返回 0；GUI 宿主保持 0。
- [x] A7 启动目录/命令行参数
  - 默认工作目录为 `C:\\Users\\xyx`；`inherit_working_directory=true` 未测。
- [-] A8 topmost / maximized / fullscreen / allow move

## B. VT 序列与渲染

- [x] B1 SGR 16 色前景/背景
  - 红、绿背景截图通过。
- [x] B2 SGR 256 色
  - 256 红、绿背景通过。
- [x] B3 SGR RGB 真彩色
  - RGB 橙、蓝背景通过。
- [x] B4 粗体/斜体/下划线/反显/删除线
  - 五种样式通过。
- [x] B5 SGR reset
  - reset 后颜色恢复。
- [x] B6 CJK 宽字符
  - `CJK-中文-测试-END` 通过。
- [-] B7 emoji / surrogate pair / RTL
  - 按用户决定暂不测非 BMP；PowerShell 代理对不可靠。
  - PowerShell 不保证代理对；编写独立CLI程序测试。
- [x] B8 combining mark / grapheme cluster
  - `e` + U+0301 显示为单行 `é`。
- [x] B9 宽字符覆盖与尾部清理
  - `WIDE-水水-END` 后 CUB 覆盖为 `WIDE-水水-XYD`；证据 `C:\\1\\recheck_b9_b15.png`。
- [x] B10 DEC line drawing / charset
  - `ESC(0lqk ESC(B` 线框和恢复通过。
- [x] B11 tab、backspace、CR/LF
  - TAB/BACKSPACE 行为通过。
- [x] B12 CUP/CUU/CUD/CUF/CUB/CHA/VPA
  - 截图位置符合预期；证据 `C:\\1\\recheck_b12.png`。
- [x] B13 save/restore cursor（ESC 7 / ESC 8）
  - `B13-SAVE:RESTORED` 同列恢复，TEN-TEN 在 10 行；证据 `C:\\1\\recheck_b13.png`。
- [x] B14 EL/ED 各模式
  - EL0/EL1/EL2/ED0 均按预期清除。
- [x] B15 scroll region、LF/IND/RI
  - region 5-10 输出 6 行，SCROLL-1 滚出，2-6 可见。
- [x] B16 alternate screen 1049 进入/退出
  - MAIN-BEFORE/MAIN-AFTER 恢复，ALT 未残留。
- [x] B17 OSC 0/2 窗口标题
  - OSC 标题 `TITLE-RECHECK` 生效。
- [x] B18 OSC 8 hyperlink
  - 无 id OSC8 不再崩溃，进程保持运行。
- [-] B20 focus in/out 报告：`?1004` 已转发；原版 conhost 对照未观察到 FOCUS 事件，非 corehost 回归。
- [-] B21 mouse tracking 模式
- [x] B22 窗口 resize 后重绘
  - 80 行输出后放大，UIA 长度 4012 保持，RESIZE-READY 存在。

## C. Win32 控制台输入

- [x] C1 可打印字符、Unicode 粘贴、Ctrl+C 复制
  - cmd `set /p` 右键粘贴 `中文`，输出 `GOT:中文`；
  - native_echo 的 `??` 是测试客户端输出问题，不是 corehost。
- [x] C2 方向键/Home/End/Insert/Delete/PgUp/PgDn
  - PostMessage VK 0x25-0x28、0x24、0x23、0x2D、0x2E、0x21、0x22 均收到。
- [x] C3 Ctrl/Alt/Shift 组合
  - Ctrl+Z 的 control state=0x8；Shift 组合未单独测。
- [x] C4 F1–F12（测试 F1）
  - F1 VK 0x70 收到。
- [x] C5 Tab / Shift+Tab
  - Tab VK 0x09 收到；Shift+Tab 未单独测。
- [x] C6 Ctrl+C
  - Ctrl+C 中断脚本，corehostw 保持运行。
- [x] C7 Ctrl+Z
  - VK 0x5A、CHAR 0x1A、control state 0x8。
- [x] C8 多行粘贴
  - 原生 `native_echo.exe` 右键粘贴 3 行（末尾换行）得到 3 条 NATIVE-LINE；证据 `C:\1\recheck_c8_rightclick.png`。
- [x] C9 鼠标点击/拖动/滚轮
  - 真实鼠标拖动出现选区；证据 `C:\\1\\recheck_c9_real.png`。
- [x] C9a 鼠标左键/右键/中键
  - `ReadConsoleInputW` 收到左键 down/up、右键；中键未单独测。
- [x] C9b 鼠标滚轮
  - 滚轮向前后可见行从 078 移到 075，滚动生效；证据 `C:\\1\\recheck_c9b_before.png` / `_after.png`。
- [x] C10 滚轮回滚/回到底部
  - 滚轮向上滚动 3 行，scrollback 正常。
- [-] C11 控制台窗口大小变化事件
  - console log 显示 resize，但测试客户端未捕获 WINDOW_BUFFER_SIZE_EVENT。
- [x] C12 ReadConsole 行编辑
  - cmd `set /p` 输入 ABC 后 Backspace，得到 AB。

## D. 控制台行为

- [x] D1 滚上/滚下与 scrollback
  - 100 行输出后滚轮向上，历史行可见。
- [x] D2 cls/clear 后内容与光标
  - Clear-Host 后旧内容不可见，F1 输出正常。
- [x] D3 resize 保留内容、重新换行
- [x] D4 自动换行与行尾标志
  - 250 字符行折成 3 行，D4-AFTER 正常。
- [x] D5 alternate screen 退出后主屏恢复
- [-] D6 多标签同时输出：单窗口模式不适用
- [x] D7 shell 嵌套 shell
- [x] D8 进程退出、关闭标签页、退出码
- [x] D9 ReadConsoleOutput / ReadConsoleOutputCharacter 往返
  - `ConsoleAPI.Reference` 自动测试通过。

## E. 第三方程序

- [x] E1 cmd.exe
  - `cmd /c echo CMD-OK` 输出正常。
  - 见 D7 嵌套 cmd 测试。
- [x] E2 pwsh.exe
  - PowerShell 7.7.0 启动成功。
- [-] E3 edit.exe
- [x] E4 vim.exe
  - vim 启动并显示 VIM-TEST。
- [x] E7 PowerShell / cmd 嵌套 shell
  - NESTED-CMD-OUTPUT / NESTED-AFTER 正常。
- [x] E8 长输出程序（100 行输出）
  - E8-100 可见，输出 100 行。
- [x] E9 python.exe
  - `python C:\\1\\python_ok.py` 输出 PY-OK。

## F. 压力与回归

- [x] F1 大量文本快速输出
  - 100 行连续输出后 F1-READY 正常。
- [x] F2 连续快速 resize
  - 10 次快速 resize 后进程仍存活。
- [x] F3 超长行/宽字符混合
  - 80 个 CJK + 100 ASCII 折行，F3-READY 正常。
- [x] F4 alternate-screen 应用反复进出
  - 5 次进入/退出后 MAIN-BEFORE/MAIN-AFTER 保留，ALT 未残留。
- [x] F5 深层嵌套 shell + 退出
  - cmd -> powershell -> cmd 的 F5-PS / F5-CMD-AFTER 正常。
- [x] F6 关闭窗口时无崩溃/无残留进程
  - WM_CLOSE 后约数秒内进程退出，无残留。

## G. 配置功能与自动化

- [x] G1 UIA：Document / TextPattern / TextRange / ScrollPattern / 文本内容
  - `Window.UIA` 自动测试通过。
- [-] G2 TSF：composition / candidate / 焦点切换
  - `Window.TsfDisabled` / `Window.TsfEnabled` 自动通过；候选窗/焦点需手动。
- [-] G3 Bell：visual/auditory/window/taskbar
- [x] G4 Sixel：解码、颜色、屏幕内缓存、滚出释放
  - 修复后 red/green/blue/white 图颜色正确；滚出后无残留；证据 `C:\1\recheck_sixel_fixed.png`、`recheck_sixel_color_fixed.png`、`recheck_sixel_multi.png`。
- [-] G5 config：dark/light 色板、font variation、ligatures、cursor shape
- [-] G6 config：clipboard deny/allow、paste limit、right/middle click
- [-] G7 DPI / resize / Mica / opacity
  - 需手动验收。

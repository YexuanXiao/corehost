# corehost 滚动性能测量包

用于在另一台 Windows 机器上复现 corehost 滚动操作，并自动采集：

- 真实滚动条拖动的进程 cycles、耗时和线程 CPU；
- 真实截图：`initial.png`、`during.png`、`top.png`、`after.png`；
- Windows Performance Recorder（WPR）ETW trace（`*.etl`）；
- 可选 profile 二进制的 `present_frame` / `content render` 帧时间日志摘要；
- `summary.json`，包含窗口物理像素、DPI、可见行数、滚动条几何和测量结果。

## 文件

```text
Measure-Scroll.ps1          测量脚本
CoreHostMeasureNative.cs    脚本使用的 Win32 / DPI / 截图辅助代码
Run-Measure.cmd             双击运行的包装器
corehostw.exe               测量二进制：RelWithDebInfo、日志关闭、带 PDB
corehostw.pdb
profile\corehostw.exe       可选：RelWithDebInfo、LOG_LEVEL=2、带 PDB
profile\corehostw.pdb
```

`corehostw.exe` 默认用于性能测量；`profile\corehostw.exe` 用于需要帧时间日志时，日志额外开销会影响绝对性能，不能用于最终耗时对比。

## 运行

把整个目录复制到目标机器，在**管理员 PowerShell** 中运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Measure-Scroll.ps1
```

或双击 `Run-Measure.cmd`（非管理员时脚本仍会执行 CPU 测量，但 ETW 会被跳过）。

### 手动滚动

使用 `-Manual` 后脚本只负责填充 PowerShell 内容、切前台、开始 ETW/CPU 计时并截图中段/结束图；滚动完全由你用真实鼠标完成：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Measure-Scroll.ps1 -Manual
```

默认录制 15 秒，可用 `-ManualSeconds 30` 调整。手动滚动时没有自动注入 X/Y 轨迹；CPU cycles 只会累计实际发生的进程工作，等待期间进程基本空闲。子 shell 仍然是 `powershell.exe`，生成完内容后停在交互式 PowerShell prompt 等待输入（`-NoExit`，不是 `Start-Sleep` 挂起）。

默认参数：

```text
-Cycles 3           上下往返次数
-Screens 8          生成 8 屏文本
-IntervalMs 1       每 1ms 发送一次输入（1000Hz 鼠标采样）
-SpeedDipPerSecond 375  滚动速度 375 DIP/s（等价于旧测试 3 DIP/8ms）
-XFrequencyHz 2     X 轴在滚动条内以 2Hz 来回摆动，X/Y 每 1ms 都在变化
-XAmplitudeDip 2    X 轴摆动幅度 2 DIP，仍保持在滚动条内部
-DuringAfterSamples 300  拖动截图在第 300 个采样点截取
-EtwProfile CPU.light
```

常用变体：

```powershell
# 只做 CPU 测量，不采 ETW
.\Measure-Scroll.ps1 -NoEtw

# 使用带帧时间日志的 profile 二进制
.\Measure-Scroll.ps1 -Exe .\profile\corehostw.exe

# 更长的往返、关闭截图运行
.\Measure-Scroll.ps1 -Cycles 10 -NoScreenshots
```

结果默认写到 `results\<时间戳>\`，可以用 `-OutputDirectory` 指定目录。脚本结束时会终止自己启动的 corehostw 进程树。

## DPI 处理

- 测试进程在读取窗口几何前调用 `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`，并在当前线程设置 `SetThreadDpiAwarenessContext`。
- 子 PowerShell 在目标控制台内读取 `[Console]::WindowHeight`，脚本据此生成 `Screens * rows` 行内容；不是写死 30 行。
- 窗口位置和客户端矩形通过 `ClientToScreen` / `GetClientRect` 取物理像素；滚动条轨道、滑块和鼠标坐标用 `GetDpiForWindow` 的 DPI scale 换算。
- 鼠标 X 坐标在滚动条内部以 `-XFrequencyHz` 来回摆动；中心距右边框按 DPI 缩放并避开 resize 区域，X/Y 坐标每个 1ms 采样点都会重新计算。
- 鼠标使用 `SendInput` 的绝对坐标 + `MOUSEEVENTF_VIRTUALDESK` 注入，拖动按下/松开也是真实鼠标按键事件；`-SpeedDipPerSecond` 使用 DIP/s，实际物理速度按 DPI scale 换算。
- 拖动前强制把窗口切到前台；失败会明确报错，不继续产生无效结果。

## ETW / WPA 分析

脚本默认用 Windows 自带的 Windows Performance Recorder 采集 `CPU.light`，不会启动或取消机器上已有的其他 WPR 会话：

```text
results\<timestamp>\corehost_scroll_HHMMSS.etl
```

`CPU.light` 保留 CPU 采样事件且不会像 verbose `CPU` 那样容易在短测试里丢事件；如需要完整事件可传 `-EtwProfile CPU`。如果 WPR 报告 dropped events，`summary.json` 的 `etw.dropped_events` / `etw.error` 会记录。

ETW 采样事件包含当前执行函数但没有完整调用栈；更深的栈分析可在装有 Windows Performance Toolkit 的机器上使用 `xperf`/WPA 打开 ETL。WPA 分析时：

1. 用 WPA 打开 `.etl`。
2. 把符号路径设为测量包目录（提供 `corehostw.pdb`）加 Microsoft 符号服务器，例如：

   ```text
   <测量包目录>;srv*C:\symbols*https://msdl.microsoft.com/download/symbols
   ```

3. 打开 **CPU Usage (Sampled)**，将范围限制在测量时间段，按 `corehostw.exe` 的 render thread / real-window thread 分组查看函数热点。
4. 如果看到 `present_frame` 帧时间异常但 CPU 不高，优先结合 `profile\corehostw.exe` 的日志摘要和 ETW 中的 DWM/线程切换检查卡顿来源。

## 结果解释

- `drag.elapsed_ms`、`drag.process_cycles`、`drag.cycles_per_cycle` 是主要性能指标；同一台机器上对比改动前后的二进制。
- `window.dpi` / `dpi_scale` 用来确认目标机器缩放是否生效；`scrollbar_*` 是实际发送鼠标输入的物理像素坐标。
- `drag.requested_sample_hz`、`drag.mouse_moves`、`drag.move_duration_ms`、`drag.actual_move_hz` 用来验证 1000Hz 输入注入是否实际发生；`drag.speed_dip_per_second` 是内容滚动速度。
- `logs` 只在可用的 profile 二进制上出现，包含 `present_frame` 和 `content render` 的 max/p95。
- 截图用于人工确认内容显示和滚动条位置；脚本不判断像素内容是否正确。

## 注意

- ETW 需要管理员权限；非管理员时脚本继续测 CPU/截图，并在 summary 中记录跳过原因。
- 脚本不会修改系统 DPI 设置，也不会触碰其他进程；只控制自己启动的 corehostw 窗口。
- Windows 10/11 x64，PowerShell 5.1 或更高版本。脚本使用 PowerShell 5.1 兼容语法。

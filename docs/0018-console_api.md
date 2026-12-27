# Windows 控制台 API

## 0. 范围和引用

本文档定义控制台实际处理的 Layer 1、Layer 2、Layer 3 API 消息。控制台 I/O 的顶层协议、`CONSOLE_MSG_HEADER`、`CONSOLE_IO_USER_DEFINED` 外层、对象和句柄模型、ABI 调用参数以及生命周期见 [0017-console_io.md](0017-console_io.md)。本文档引用这些定义，不重复定义。

API 通用校验和完成规则见 0017 §6.3；ConDrv 请求、完成和对象类型见 0017 §17.1–17.3。本文档只列控制台实际处理的 API；旧版或未实现的 API 在 §5 统一说明。

## 1. 已实现 API 表

### 1.1 Layer 1

| API 号 | API | 请求消息 |
|---|---|---|
| 0x01000000 | `ConsolepGetCP` | `CONSOLE_GETCP_MSG` |
| 0x01000001 | `ConsolepGetMode` | `CONSOLE_MODE_MSG` |
| 0x01000002 | `ConsolepSetMode` | `CONSOLE_MODE_MSG` |
| 0x01000003 | `ConsolepGetNumberOfInputEvents` | `CONSOLE_GETNUMBEROFINPUTEVENTS_MSG` |
| 0x01000004 | `ConsolepGetConsoleInput` | `CONSOLE_GETCONSOLEINPUT_MSG` |
| 0x01000005 | `ConsolepReadConsole` | `CONSOLE_READCONSOLE_MSG` |
| 0x01000006 | `ConsolepWriteConsole` | `CONSOLE_WRITECONSOLE_MSG` |
| 0x01000008 | `ConsolepGetLangId` | `CONSOLE_LANGID_MSG` |

`ConsolepGetLangId` 列入此表是因为它有固定错误结果，不属于 §5 的通用未实现 API 规则。

### 1.2 Layer 2

| API 号 | API | 请求消息 |
|---|---|---|
| 0x02000000 | `ConsolepFillConsoleOutput` | `CONSOLE_FILLCONSOLEOUTPUT_MSG` |
| 0x02000001 | `ConsolepGenerateCtrlEvent` | `CONSOLE_CTRLEVENT_MSG` |
| 0x02000002 | `ConsolepSetActiveScreenBuffer` | 无 API 消息体 |
| 0x02000003 | `ConsolepFlushInputBuffer` | 无 API 消息体 |
| 0x02000004 | `ConsolepSetCP` | `CONSOLE_SETCP_MSG` |
| 0x02000005 | `ConsolepGetCursorInfo` | `CONSOLE_GETCURSORINFO_MSG` |
| 0x02000006 | `ConsolepSetCursorInfo` | `CONSOLE_SETCURSORINFO_MSG` |
| 0x02000007 | `ConsolepGetScreenBufferInfo` | `CONSOLE_SCREENBUFFERINFO_MSG` |
| 0x02000008 | `ConsolepSetScreenBufferInfo` | `CONSOLE_SCREENBUFFERINFO_MSG` |
| 0x02000009 | `ConsolepSetScreenBufferSize` | `CONSOLE_SETSCREENBUFFERSIZE_MSG` |
| 0x0200000A | `ConsolepSetCursorPosition` | `CONSOLE_SETCURSORPOSITION_MSG` |
| 0x0200000B | `ConsolepGetLargestWindowSize` | `CONSOLE_GETLARGESTWINDOWSIZE_MSG` |
| 0x0200000C | `ConsolepScrollScreenBuffer` | `CONSOLE_SCROLLSCREENBUFFER_MSG` |
| 0x0200000D | `ConsolepSetTextAttribute` | `CONSOLE_SETTEXTATTRIBUTE_MSG` |
| 0x0200000E | `ConsolepSetWindowInfo` | `CONSOLE_SETWINDOWINFO_MSG` |
| 0x0200000F | `ConsolepReadConsoleOutputString` | `CONSOLE_READCONSOLEOUTPUTSTRING_MSG` |
| 0x02000010 | `ConsolepWriteConsoleInput` | `CONSOLE_WRITECONSOLEINPUT_MSG` |
| 0x02000011 | `ConsolepWriteConsoleOutput` | `CONSOLE_WRITECONSOLEOUTPUT_MSG` |
| 0x02000012 | `ConsolepWriteConsoleOutputString` | `CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG` |
| 0x02000013 | `ConsolepReadConsoleOutput` | `CONSOLE_READCONSOLEOUTPUT_MSG` |
| 0x02000014 | `ConsolepGetTitle` | `CONSOLE_GETTITLE_MSG` |
| 0x02000015 | `ConsolepSetTitle` | `CONSOLE_SETTITLE_MSG` |

### 1.3 Layer 3

| API 号 | API | 请求消息 |
|---|---|---|
| 0x03000001 | `ConsolepGetMouseInfo` | `CONSOLE_GETMOUSEINFO_MSG` |
| 0x03000003 | `ConsolepGetFontSize` | `CONSOLE_GETFONTSIZE_MSG` |
| 0x03000004 | `ConsolepGetCurrentFont` | `CONSOLE_CURRENTFONT_MSG` |
| 0x0300000D | `ConsolepSetDisplayMode` | `CONSOLE_SETDISPLAYMODE_MSG` |
| 0x03000011 | `ConsolepGetDisplayMode` | `CONSOLE_GETDISPLAYMODE_MSG` |
| 0x03000012 | `ConsolepAddAlias` | `CONSOLE_ADDALIAS_MSG` |
| 0x03000013 | `ConsolepGetAlias` | `CONSOLE_GETALIAS_MSG` |
| 0x03000014 | `ConsolepGetAliasesLength` | `CONSOLE_GETALIASESLENGTH_MSG` |
| 0x03000015 | `ConsolepGetAliasExesLength` | `CONSOLE_GETALIASEXESLENGTH_MSG` |
| 0x03000016 | `ConsolepGetAliases` | `CONSOLE_GETALIASES_MSG` |
| 0x03000017 | `ConsolepGetAliasExes` | `CONSOLE_GETALIASEXES_MSG` |
| 0x03000018 | `ConsolepExpungeCommandHistory` | `CONSOLE_EXPUNGECOMMANDHISTORY_MSG` |
| 0x03000019 | `ConsolepSetNumberOfCommands` | `CONSOLE_SETNUMBEROFCOMMANDS_MSG` |
| 0x0300001A | `ConsolepGetCommandHistoryLength` | `CONSOLE_GETCOMMANDHISTORYLENGTH_MSG` |
| 0x0300001B | `ConsolepGetCommandHistory` | `CONSOLE_GETCOMMANDHISTORY_MSG` |
| 0x0300001F | `ConsolepGetConsoleWindow` | `CONSOLE_GETCONSOLEWINDOW_MSG` / `CONSOLE_GETCONSOLEWINDOW_MSG64` |
| 0x03000028 | `ConsolepGetSelectionInfo` | `CONSOLE_GETSELECTIONINFO_MSG` |
| 0x03000029 | `ConsolepGetConsoleProcessList` | `CONSOLE_GETCONSOLEPROCESSLIST_MSG` |
| 0x0300002A | `ConsolepGetHistory` | `CONSOLE_HISTORY_MSG` |
| 0x0300002B | `ConsolepSetHistory` | `CONSOLE_HISTORY_MSG` |
| 0x0300002C | `ConsolepSetCurrentFont` | `CONSOLE_CURRENTFONT_MSG` |

## 2. Layer 1 API 消息

Layer 1 API 使用 `CONSOLE_MSG_HEADER` 和 0017 §6.1 的 USER_DEFINED 外层。以下只列实际处理的 Layer 1 API；其字段语义、前置条件和后置条件如下。
### 2.1 `ConsolepGetCP`

```c
typedef struct _CONSOLE_GETCP_MSG {
    OUT ULONG CodePage;
    IN BOOLEAN Output;
} CONSOLE_GETCP_MSG, *PCONSOLE_GETCP_MSG;
```

| 字段 | 使用 |
|---|---|
| `Output` | 非零时查询输出代码页，零时查询输入代码页 |
| `CodePage` | 返回对应代码页 |

前置条件：进程已经在控制台中，请求消息完整。后置条件：成功时填写 `CodePage`，不改变控制台状态。

### 2.2 `ConsolepGetMode` / `ConsolepSetMode`

```c
typedef struct _CONSOLE_MODE_MSG {
    IN OUT ULONG Mode;
} CONSOLE_MODE_MSG, *PCONSOLE_MODE_MSG;
```

- `GetMode`：读取当前输入模式或输出模式到 `Mode`；
- `SetMode`：用 `Mode` 修改输入模式或输出模式；
- 输入/输出模式由请求的 `Object` 句柄选择；控制台输入缓冲区和屏幕缓冲区各有独立模式；
- `Object` 为 0 时按当前输入对象处理；
- 对已经关闭、类型错误或不属于当前进程的句柄，返回无效句柄错误；
- 前置条件：目标输入/输出对象存在；后置条件：`GetMode` 不改变状态，`SetMode` 改变对应模式并影响后续输入/输出行为。

### 2.3 `ConsolepGetNumberOfInputEvents`

```c
typedef struct _CONSOLE_GETNUMBEROFINPUTEVENTS_MSG {
    OUT ULONG ReadyEvents;
} CONSOLE_GETNUMBEROFINPUTEVENTS_MSG, *PCONSOLE_GETNUMBEROFINPUTEVENTS_MSG;
```

前置条件：当前进程连接有效。后置条件：`ReadyEvents` 返回当前等待读取的输入事件数量；不消费输入事件。

### 2.4 `ConsolepGetConsoleInput`

```c
typedef struct _CONSOLE_GETCONSOLEINPUT_MSG {
    OUT ULONG NumRecords;
    IN USHORT Flags;
    IN BOOLEAN Unicode;
} CONSOLE_GETCONSOLEINPUT_MSG, *PCONSOLE_GETCONSOLEINPUT_MSG;
```

| 字段 | 使用 |
|---|---|
| `Flags` | `CONSOLE_READ_NOREMOVE`、`CONSOLE_READ_NOWAIT` 组合 |
| `Unicode` | 非零时以 Unicode 字符填充 `INPUT_RECORD`；零时使用输出代码页转换为窄字符 |
| `NumRecords` | 返回写入的记录数量 |

输出记录紧接固定消息之后，每项为 `INPUT_RECORD`，记录数由 `OutputSize` 中的剩余容量和当前可用事件数共同决定。

前置条件：目标输入对象有效；`Flags` 不含未定义位。后置条件：

- `CONSOLE_READ_NOREMOVE` 置位时只查看不消费；
- `CONSOLE_READ_NOWAIT` 置位时无输入也立即返回；
- 两者都不置位且当前没有可读事件时，请求保持 pending，等待输入到达；
- 成功时 `NumRecords` 是已写入记录数，`CD_IO_COMPLETE.IoStatus.Information` 是已写入记录的字节数。

### 2.5 `ConsolepReadConsole`

```c
typedef struct _CONSOLE_READCONSOLE_MSG {
    IN BOOLEAN Unicode;
    IN BOOLEAN ProcessControlZ;
    IN USHORT ExeNameLength;
    IN ULONG InitialNumBytes;
    IN ULONG CtrlWakeupMask;
    OUT ULONG ControlKeyState;
    OUT ULONG NumBytes;
} CONSOLE_READCONSOLE_MSG, *PCONSOLE_READCONSOLE_MSG;
```

| 字段 | 使用 |
|---|---|
| `Unicode` | 输入/输出字符编码选择 |
| `ProcessControlZ` | 是否把 Ctrl+Z 作为文件结束控制字符处理 |
| `ExeNameLength` | 输入负载中程序名部分的 UTF-16 字符数 |
| `InitialNumBytes` | 初始输入文本的字节数 |
| `CtrlWakeupMask` | 置位的控制字符可作为唤醒字符 |
| `ControlKeyState` | 返回最终控制键状态 |
| `NumBytes` | 返回读取的字节数 |

`ReadConsole` 的输入负载位于固定消息之后；初始文本位于程序名之后，长度为 `InitialNumBytes`。输出文本位于固定消息之后，容量由 `OutputSize - sizeof(CONSOLE_READCONSOLE_MSG)` 决定。

前置条件：输入对象有效；输出区至少容纳固定消息。后置条件：

- 行输入模式下未满足换行/唤醒条件时保持 pending；
- 无缓冲输入或可立即完成的输入路径按行的实际状态完成；
- 完成时填写 `NumBytes`、`ControlKeyState` 和输出文本区；
- 输出空间不足时只能返回实际放得下的内容，不能越过客户端输出区写入。

### 2.6 `ConsolepWriteConsole`

```c
typedef struct _CONSOLE_WRITECONSOLE_MSG {
    OUT ULONG NumBytes;
    IN BOOLEAN Unicode;
} CONSOLE_WRITECONSOLE_MSG, *PCONSOLE_WRITECONSOLE_MSG;
```

- `Unicode` 非零时，固定消息后的输入负载按 UTF-16 解释；为零时按输出代码页解释；
- `NumBytes` 返回被控制台消费的字节数；
- 前置条件：输出对象有效，输入负载长度与 `Unicode` 一致；
- 后置条件：成功时输入文本写入控制台输出，`NumBytes` 与实际消费量一致。

### 2.7 `ConsolepGetLangId`

```c
typedef struct _CONSOLE_LANGID_MSG {
    OUT LANGID LangId;
} CONSOLE_LANGID_MSG, *PCONSOLE_LANGID_MSG;
```

控制台必须把 `ConsolepGetLangId` 作为固定错误结果处理：

- 请求完成后 `CD_IO_COMPLETE.IoStatus.Status` 必须是 `STATUS_NOT_SUPPORTED`；
- 不能返回 `STATUS_SUCCESS`，不能把 `LangId` 当作成功结果发布；
- 不能返回 `STATUS_NOT_IMPLEMENTED`；该 API 的固定结果不是“未实现”，而是“不支持”；
- 不需要读取或改写 `LangId` 的成功路径。

前置条件：API 消息由控制台处理。后置条件：完成状态为 `STATUS_NOT_SUPPORTED`，不产生成功输出。

## 3. Layer 2 API 消息

Layer 2 API 的消息结构如下。除特别说明外，API 的前置条件遵循 0017 §6.3：API 消息和所需固定描述符完整，句柄属于当前进程，输出容量满足该 API 的固定描述符；后置条件为填写对应输出字段或返回错误。

### 3.1 控制事件

```c
typedef struct _CONSOLE_CTRLEVENT_MSG {
    IN ULONG CtrlEvent;
    IN ULONG ProcessGroupId;
} CONSOLE_CTRLEVENT_MSG, *PCONSOLE_CTRLEVENT_MSG;
```

字段语义见 0017 §8。`CtrlEvent` 只接受 `CTRL_C_EVENT` 或 `CTRL_BREAK_EVENT`；`ProcessGroupId` 为 0 时选择全部进程。前置条件：事件有效，目标进程组存在。后置条件：事件进入控制事件交付路径，不进入 `INPUT_RECORD` 输入队列。

### 3.2 输出填充和文本属性

```c
typedef struct _CONSOLE_FILLCONSOLEOUTPUT_MSG {
    IN COORD WriteCoord;
    IN ULONG ElementType;
    IN USHORT Element;
    IN OUT ULONG Length;
} CONSOLE_FILLCONSOLEOUTPUT_MSG, *PCONSOLE_FILLCONSOLEOUTPUT_MSG;
```

- `WriteCoord` 是填充起点；
- `ElementType` 取值 `CONSOLE_ASCII`、`CONSOLE_REAL_UNICODE`、`CONSOLE_FALSE_UNICODE`、`CONSOLE_ATTRIBUTE`；
- `Element` 按 `ElementType` 解释为字符或属性；
- `Length` 是请求填充数量，返回实际填充数量；
- 前置条件：起点在屏幕缓冲区内、元素类型合法；
- 后置条件：从起点开始填充，不超过缓冲区边界和请求数量。

```c
typedef struct _CONSOLE_SETTEXTATTRIBUTE_MSG {
    IN USHORT Attributes;
} CONSOLE_SETTEXTATTRIBUTE_MSG, *PCONSOLE_SETTEXTATTRIBUTE_MSG;
```

设置当前屏幕缓冲区的默认字符属性；后续写入使用该属性。前置条件：输出对象有效。后置条件：默认属性更新，不清除已有屏幕内容。

### 3.3 代码页

```c
typedef struct _CONSOLE_SETCP_MSG {
    IN ULONG CodePage;
    IN BOOLEAN Output;
} CONSOLE_SETCP_MSG, *PCONSOLE_SETCP_MSG;
```

- `Output` 非零时设置输出代码页，否则设置输入代码页；
- `CodePage` 是请求的代码页；
- 后置条件：成功时只改变对应方向的代码页，不改变另一方向的代码页。

### 3.4 光标

```c
typedef struct _CONSOLE_GETCURSORINFO_MSG {
    OUT ULONG CursorSize;
    OUT BOOLEAN Visible;
} CONSOLE_GETCURSORINFO_MSG, *PCONSOLE_GETCURSORINFO_MSG;

typedef struct _CONSOLE_SETCURSORINFO_MSG {
    IN ULONG CursorSize;
    IN BOOLEAN Visible;
} CONSOLE_SETCURSORINFO_MSG, *PCONSOLE_SETCURSORINFO_MSG;
```

- `CursorSize` 使用百分比形式的控制台光标尺寸；`Visible` 控制光标可见性；
- `SetCursorInfo` 对无效尺寸返回参数错误；
- `GetCursorInfo` 不改变光标，`SetCursorInfo` 只改变光标尺寸/可见性。

```c
typedef struct _CONSOLE_SETCURSORPOSITION_MSG {
    IN COORD CursorPosition;
} CONSOLE_SETCURSORPOSITION_MSG, *PCONSOLE_SETCURSORPOSITION_MSG;
```

前置条件：目标坐标在屏幕缓冲区范围内。后置条件：光标移动到目标位置；越界返回参数错误。

### 3.5 屏幕缓冲区信息

```c
typedef struct _CONSOLE_SCREENBUFFERINFO_MSG {
    IN OUT COORD Size;
    IN OUT COORD CursorPosition;
    IN OUT COORD ScrollPosition;
    IN OUT USHORT Attributes;
    IN OUT COORD CurrentWindowSize;
    IN OUT COORD MaximumWindowSize;
    IN OUT USHORT PopupAttributes;
    IN OUT BOOLEAN FullscreenSupported;
    IN OUT COLORREF ColorTable[16];
} CONSOLE_SCREENBUFFERINFO_MSG, *PCONSOLE_SCREENBUFFERINFO_MSG;

typedef struct _CONSOLE_SETSCREENBUFFERSIZE_MSG {
    IN COORD Size;
} CONSOLE_SETSCREENBUFFERSIZE_MSG, *PCONSOLE_SETSCREENBUFFERSIZE_MSG;
```

`GetScreenBufferInfo` 输出屏幕缓冲区尺寸、光标位置、滚动位置、默认属性、窗口尺寸、窗口最大尺寸、弹出属性、全屏支持标志和颜色表。`SetScreenBufferInfo` 使用同一结构修改缓冲区尺寸、窗口尺寸、默认属性、弹出属性和颜色表；不改变输入缓冲区。`SetScreenBufferSize` 只修改屏幕缓冲区尺寸并保持光标和当前窗口在有效范围内。

前置条件：请求的尺寸/窗口为正数，窗口不超过缓冲区尺寸；后置条件：成功时控制台状态与屏幕缓冲区同步更新，必要时产生窗口缓冲区尺寸输入事件。

### 3.6 窗口和滚动

```c
typedef struct _CONSOLE_SETWINDOWINFO_MSG {
    IN BOOLEAN Absolute;
    IN SMALL_RECT Window;
} CONSOLE_SETWINDOWINFO_MSG, *PCONSOLE_SETWINDOWINFO_MSG;

typedef struct _CONSOLE_GETLARGESTWINDOWSIZE_MSG {
    OUT COORD Size;
} CONSOLE_GETLARGESTWINDOWSIZE_MSG, *PCONSOLE_GETLARGESTWINDOWSIZE_MSG;
```

- `SetWindowInfo` 的 `Absolute` 为真时 `Window` 使用缓冲区绝对坐标；否则使用当前位置的相对偏移；
- `Window` 必须完全落在屏幕缓冲区内；
- `GetLargestWindowSize` 输出当前可用的最大窗口字符尺寸；
- 前置条件：窗口矩形有效；后置条件：只改变视口/窗口位置，不隐式改变屏幕缓冲区尺寸。

```c
typedef struct _CONSOLE_SCROLLSCREENBUFFER_MSG {
    IN SMALL_RECT ScrollRectangle;
    IN SMALL_RECT ClipRectangle;
    IN BOOLEAN Clip;
    IN BOOLEAN Unicode;
    IN COORD DestinationOrigin;
    IN CHAR_INFO Fill;
} CONSOLE_SCROLLSCREENBUFFER_MSG, *PCONSOLE_SCROLLSCREENBUFFER_MSG;
```

- `ScrollRectangle` 指定复制源区域；
- `ClipRectangle`/`Clip` 控制裁剪；
- `DestinationOrigin` 指定目标原点；
- `Fill` 是滚动后空出区域的填充字符和属性；
- `Unicode` 决定 `Fill.Char` 按 Unicode 还是按输出代码页解释；
- 后置条件：按源/目标/裁剪完成屏幕缓冲区复制和填充，不越界。

### 3.7 屏幕输出字符串

```c
typedef struct _CONSOLE_READCONSOLEOUTPUTSTRING_MSG {
    IN COORD ReadCoord;
    IN ULONG StringType;
    OUT ULONG NumRecords;
} CONSOLE_READCONSOLEOUTPUTSTRING_MSG, *PCONSOLE_READCONSOLEOUTPUTSTRING_MSG;

typedef struct _CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG {
    IN COORD WriteCoord;
    IN ULONG StringType;
    OUT ULONG NumRecords;
} CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG, *PCONSOLE_WRITECONSOLEOUTPUTSTRING_MSG;
```

`StringType` 取值：

| 值 | 名称 | 元素类型 |
|---|---|---|
| 1 | `CONSOLE_ASCII` | 单字节字符，按输出代码页转换 |
| 2 | `CONSOLE_REAL_UNICODE` | UTF-16 字符 |
| 3 | `CONSOLE_ATTRIBUTE` | `USHORT` 属性 |
| 4 | `CONSOLE_FALSE_UNICODE` | UTF-16 字符，但保留旧兼容语义 |

- `ReadConsoleOutputString` 从 `ReadCoord` 读取到变长输出区，`NumRecords` 返回元素数量，`IoStatus.Information` 返回实际字节数；`NumRecords` 为零时使用输出区容量；
- `WriteConsoleOutputString` 从变长输入区读取元素写到 `WriteCoord`，`NumRecords` 返回实际写入元素数量；
- 前置条件：坐标在屏幕缓冲区内，类型合法，输入/输出区足够；
- 后置条件：成功时只修改/读取指定区域并返回实际数量。

### 3.8 屏幕矩形读写

```c
typedef struct _CONSOLE_READCONSOLEOUTPUT_MSG {
    IN OUT SMALL_RECT CharRegion;
    IN BOOLEAN Unicode;
} CONSOLE_READCONSOLEOUTPUT_MSG, *PCONSOLE_READCONSOLEOUTPUT_MSG;

typedef struct _CONSOLE_WRITECONSOLEOUTPUT_MSG {
    IN OUT SMALL_RECT CharRegion;
    IN BOOLEAN Unicode;
} CONSOLE_WRITECONSOLEOUTPUT_MSG, *PCONSOLE_WRITECONSOLEOUTPUT_MSG;
```

- `CharRegion` 是屏幕缓冲区矩形；
- `Unicode` 选择字符宽度；
- 变长数据区包含/接收该矩形中的 `CHAR_INFO` 单元；
- 输入输出容量分别由 `InputSize`/`OutputSize` 的剩余部分限制；
- 完成时 `CharRegion` 返回实际读写的矩形；矩形被屏幕边界裁剪时，以裁剪后的矩形为准；
- 前置条件：矩形有效、元素数量与数据区一致；后置条件：只读/写该矩形，并返回实际处理数量。

### 3.9 写入输入队列

```c
typedef struct _CONSOLE_WRITECONSOLEINPUT_MSG {
    OUT ULONG NumRecords;
    IN BOOLEAN Unicode;
    IN BOOLEAN Append;
} CONSOLE_WRITECONSOLEINPUT_MSG, *PCONSOLE_WRITECONSOLEINPUT_MSG;
```

- 变长输入区是 `INPUT_RECORD` 数组；
- `Unicode` 选择记录字符编码；
- `Append` 为真时追加到输入队列末尾，否则插入到队首；
- `NumRecords` 返回实际写入数量；
- 前置条件：记录类型/长度合法；后置条件：记录进入输入队列，并按控制台规则唤醒等待中的读取。

### 3.10 标题

```c
typedef struct _CONSOLE_GETTITLE_MSG {
    OUT ULONG TitleLength;
    IN BOOLEAN Unicode;
    IN BOOLEAN Original;
} CONSOLE_GETTITLE_MSG, *PCONSOLE_GETTITLE_MSG;

typedef struct _CONSOLE_SETTITLE_MSG {
    IN BOOLEAN Unicode;
} CONSOLE_SETTITLE_MSG, *PCONSOLE_SETTITLE_MSG;
```

- `GetTitle` 的 `Original` 非零时读取原始标题，否则读取当前标题；
- `Unicode` 选择 UTF-16 或窄字符；`TitleLength` 返回完整标题字符/字节数，输出区不足时只写入可容纳部分并终止符为空；
- `SetTitle` 的变长输入区包含新标题，`Unicode` 选择编码；
- 前置条件：输出/输入区容量足够；后置条件：`GetTitle` 不改变状态，`SetTitle` 更新当前标题；当前标题为空时设置原始标题，否则保持原始标题不变。

### 3.11 无消息体的 Layer 2 API

- `ConsolepSetActiveScreenBuffer`：请求的 `Object` 是输出句柄；前置条件是该句柄有效；后置条件是切换当前活动输出对象。无固定请求消息。
- `ConsolepFlushInputBuffer`：清空当前输入队列并复位队列的输入可用状态；无固定请求消息；前置条件是输入对象有效；它不完成、不终止等待中的输入读取。

## 4. Layer 3 API 消息

### 4.1 结构定义

以下只定义控制台实际处理的 Layer 3 API 消息结构体。

```c
typedef struct _CONSOLE_GETSELECTIONINFO_MSG {
    OUT CONSOLE_SELECTION_INFO SelectionInfo;
} CONSOLE_GETSELECTIONINFO_MSG, *PCONSOLE_GETSELECTIONINFO_MSG;

typedef struct _CONSOLE_GETMOUSEINFO_MSG {
    OUT ULONG NumButtons;
} CONSOLE_GETMOUSEINFO_MSG, *PCONSOLE_GETMOUSEINFO_MSG;

typedef struct _CONSOLE_GETFONTSIZE_MSG {
    IN ULONG  FontIndex;
    OUT COORD FontSize;
} CONSOLE_GETFONTSIZE_MSG, *PCONSOLE_GETFONTSIZE_MSG;

typedef struct _CONSOLE_CURRENTFONT_MSG {
    IN BOOLEAN MaximumWindow;
    IN OUT ULONG FontIndex;
    IN OUT COORD FontSize;
    IN OUT ULONG FontFamily;
    IN OUT ULONG FontWeight;
    IN OUT WCHAR FaceName[LF_FACESIZE];
} CONSOLE_CURRENTFONT_MSG, *PCONSOLE_CURRENTFONT_MSG;

typedef struct _CONSOLE_ADDALIAS_MSG {
    IN USHORT SourceLength;
    IN USHORT TargetLength;
    IN USHORT ExeLength;
    IN BOOLEAN Unicode;
} CONSOLE_ADDALIAS_MSG, *PCONSOLE_ADDALIAS_MSG;

typedef struct _CONSOLE_GETALIAS_MSG {
    IN USHORT SourceLength;
    OUT USHORT TargetLength;
    IN USHORT ExeLength;
    IN BOOLEAN Unicode;
} CONSOLE_GETALIAS_MSG, *PCONSOLE_GETALIAS_MSG;

typedef struct _CONSOLE_GETALIASESLENGTH_MSG {
    OUT ULONG AliasesLength;
    IN BOOLEAN Unicode;
} CONSOLE_GETALIASESLENGTH_MSG, *PCONSOLE_GETALIASESLENGTH_MSG;

typedef struct _CONSOLE_GETALIASEXESLENGTH_MSG {
    OUT ULONG AliasExesLength;
    IN BOOLEAN Unicode;
} CONSOLE_GETALIASEXESLENGTH_MSG, *PCONSOLE_GETALIASEXESLENGTH_MSG;

typedef struct _CONSOLE_GETALIASES_MSG {
    IN BOOLEAN Unicode;
    OUT ULONG AliasesBufferLength;
} CONSOLE_GETALIASES_MSG, *PCONSOLE_GETALIASES_MSG;

typedef struct _CONSOLE_GETALIASEXES_MSG {
    OUT ULONG AliasExesBufferLength;
    IN BOOLEAN Unicode;
} CONSOLE_GETALIASEXES_MSG, *PCONSOLE_GETALIASEXES_MSG;

typedef struct _CONSOLE_EXPUNGECOMMANDHISTORY_MSG {
    IN BOOLEAN Unicode;
} CONSOLE_EXPUNGECOMMANDHISTORY_MSG, *PCONSOLE_EXPUNGECOMMANDHISTORY_MSG;

typedef struct _CONSOLE_SETNUMBEROFCOMMANDS_MSG {
    IN ULONG NumCommands;
    IN BOOLEAN Unicode;
} CONSOLE_SETNUMBEROFCOMMANDS_MSG, *PCONSOLE_SETNUMBEROFCOMMANDS_MSG;

typedef struct _CONSOLE_GETCOMMANDHISTORYLENGTH_MSG {
    OUT ULONG CommandHistoryLength;
    IN BOOLEAN Unicode;
} CONSOLE_GETCOMMANDHISTORYLENGTH_MSG, *PCONSOLE_GETCOMMANDHISTORYLENGTH_MSG;

typedef struct _CONSOLE_GETCOMMANDHISTORY_MSG {
    OUT ULONG CommandBufferLength;
    IN BOOLEAN Unicode;
} CONSOLE_GETCOMMANDHISTORY_MSG, *PCONSOLE_GETCOMMANDHISTORY_MSG;

typedef struct _CONSOLE_SETDISPLAYMODE_MSG {
    IN ULONG dwFlags;
    OUT COORD ScreenBufferDimensions;
} CONSOLE_SETDISPLAYMODE_MSG, *PCONSOLE_SETDISPLAYMODE_MSG;

typedef struct _CONSOLE_GETDISPLAYMODE_MSG {
    OUT ULONG ModeFlags;
} CONSOLE_GETDISPLAYMODE_MSG, *PCONSOLE_GETDISPLAYMODE_MSG;

typedef struct _CONSOLE_GETCONSOLEWINDOW_MSG {
    OUT HWND hwnd;
} CONSOLE_GETCONSOLEWINDOW_MSG, *PCONSOLE_GETCONSOLEWINDOW_MSG;

typedef struct _CONSOLE_GETCONSOLEWINDOW_MSG64 {
    OUT PVOID64 hwnd;
} CONSOLE_GETCONSOLEWINDOW_MSG64, *PCONSOLE_GETCONSOLEWINDOW_MSG64;

typedef struct _CONSOLE_GETPROCESSLIST_MSG {
    OUT ULONG dwProcessCount;
} CONSOLE_GETCONSOLEPROCESSLIST_MSG, *PCONSOLE_GETCONSOLEPROCESSLIST_MSG;

typedef struct _CONSOLE_GETHISTORY_MSG {
    OUT ULONG HistoryBufferSize;
    OUT ULONG NumberOfHistoryBuffers;
    OUT ULONG dwFlags;
} CONSOLE_HISTORY_MSG, *PCONSOLE_HISTORY_MSG;
```

#### 4.1.1 选择信息类型

`CONSOLE_GETSELECTIONINFO_MSG` 的 `SelectionInfo` 字段使用 Windows 的 `CONSOLE_SELECTION_INFO` 类型。该类型包含选择标志、选择锚点和 `SMALL_RECT` 选区；控制台只在有活动选择时填充非零字段，没有活动选择时返回零选择状态。

### 4.2 控制台实际处理的 Layer 3 API

- `ConsolepGetMouseInfo`：`CONSOLE_GETMOUSEINFO_MSG` 的 `NumButtons` 返回可用鼠标按键数；当前控制台返回 5。
- `ConsolepGetFontSize`：`FontIndex` 选择字体索引，`FontSize` 返回该字体的字符单元尺寸；索引无效时返回参数错误。
- `ConsolepGetCurrentFont`：输出当前字体的 `FontIndex`、`FontSize`、`FontFamily`、`FontWeight`、`FaceName`。
- `ConsolepSetCurrentFont`：用 `CONSOLE_CURRENTFONT_MSG` 的 `FontIndex`、`FontSize`、`FontFamily`、`FontWeight`、`FaceName` 更新当前字体设置；`FaceName` 以 NUL 结尾且不越界。
- `ConsolepSetDisplayMode`：`dwFlags` 至少包含 `CONSOLE_FULLSCREEN_MODE` 或 `CONSOLE_WINDOWED_MODE`；`ScreenBufferDimensions` 返回当前屏幕缓冲区尺寸。
- `ConsolepGetDisplayMode`：`ModeFlags` 返回当前显示模式标志。
- `ConsolepAddAlias`：变长输入区依次包含 executable、source、target 三段；长度分别由 `ExeLength`、`SourceLength`、`TargetLength` 给出，`Unicode` 选择编码。source 为空返回参数错误；target 为空时删除相同 executable/source 的别名；target 非空时新增或更新别名。
- `ConsolepGetAlias`：输入区包含 executable 和 source；`TargetLength` 返回目标字符串长度，输出区返回目标字符串；输出容量不足时返回 `STATUS_BUFFER_TOO_SMALL`。
- `ConsolepGetAliasesLength`：输入区是可选 executable 过滤字符串，`AliasesLength` 返回匹配别名的输出总字节数。
- `ConsolepGetAliasExesLength`：`AliasExesLength` 返回不同 executable 字符串的总字节数。
- `ConsolepGetAliases`：输入区是可选 executable 过滤字符串，输出区返回匹配的别名串；`AliasesBufferLength` 返回实际写入字节数。
- `ConsolepGetAliasExes`：输出区返回不同 executable 字符串；`AliasExesBufferLength` 返回实际写入字节数。
- `ConsolepExpungeCommandHistory`：清空命令历史；无额外输出。
- `ConsolepSetNumberOfCommands`：修改命令历史上限 `NumCommands`。
- `ConsolepGetCommandHistoryLength`：`CommandHistoryLength` 返回当前命令历史在指定编码下的总字节数。
- `ConsolepGetCommandHistory`：输出区返回当前命令历史字符串；`CommandBufferLength` 返回实际写入字节数。
- `ConsolepGetConsoleWindow`：`CONSOLE_GETCONSOLEWINDOW_MSG`/`CONSOLE_GETCONSOLEWINDOW_MSG64` 的 `hwnd` 返回当前控制台窗口或伪窗口句柄，语义见 0017 §6.4。
- `ConsolepGetSelectionInfo`：`SelectionInfo` 返回选择状态、锚点和矩形；没有活动选择时返回空选择状态；类型和字段语义见 4.1.1。
- `ConsolepGetConsoleProcessList`：消息和进程列表语义见 0017 §7。
- `ConsolepGetHistory` / `ConsolepSetHistory`：使用 `CONSOLE_HISTORY_MSG` 读取或修改历史缓冲区大小、历史缓冲区数量和 `dwFlags`。

这些 API 的前置条件遵循 0017 §6.3：请求固定描述符完整、字符串/数组长度不越过输入区、需要可变输出时有足够的输出容量；后置条件是输出字段和 `CD_IO_COMPLETE.IoStatus.Information` 与实际处理数量一致，错误时不得留下成功输出。

### 4.3 API 使用的 Windows 类型

以下 API 消息使用的 Windows SDK 类型按 Windows SDK 定义解释；本文不定义替代布局：

| 类型 | API 用途 |
|---|---|
| `SMALL_RECT` | 屏幕区域、窗口矩形、选区矩形 |
| `CHAR_INFO` | 屏幕缓冲区读写和滚动的字符/属性单元 |
| `INPUT_RECORD` | Layer 1/2 输入读取/写入事件的数组元素 |
| `CONSOLE_SELECTION_INFO` | `CONSOLE_GETSELECTIONINFO_MSG.SelectionInfo` |

`COORD` 等同时用于控制台协议的类型见 [0017-console_io.md](0017-console_io.md) §17.5。

## 5. 旧版和未实现 API

ABI 头文件还定义了控制台当前不处理的 Layer 1/2/3 API。这些 API 不列入 §1–§4；调用方发送这些 API 时，服务器按 0017 §6.3.6 返回相应的不支持/非法功能状态。该规则对所有未实现的旧版 API 统一适用，本文档不再逐项列出它们，也不为它们定义成功的空操作行为。§2.7 中固定返回 `STATUS_NOT_SUPPORTED` 的 `ConsolepGetLangId` 不属于这些未实现 API，按 §2.7 单独规定处理。

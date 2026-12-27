# Windows 控制台 I/O

## 0. 适用范围和用途

本文描述 Windows 控制台主机端的 I/O 协议、ABI 和启动方式，供控制台主机实现者使用。

本文覆盖：

- server 句柄的创建、传递和生存期；
- 控制台会话的 CONNECT、对象创建和关闭；
- `CONSOLE_IO_USER_DEFINED` 的外层协议、公共校验和完成规则；
- Layer 1/2/3 控制台 API 消息和字段语义见 [0018-console_api.md](0018-console_api.md)；
- 控制台进程、进程列表和控制事件；
- ConPTY 的信号管道、VT 输入管道、VT 输出管道；
- `IConsoleHandoff`、`ITerminalHandoff`；
- 各启动模式的共同流程和差异。

本文不覆盖：

- 控制台屏幕内容、光标、属性、标题、历史记录等业务状态的具体语义；
- 终端模拟器的窗口、渲染、标签页和输入法实现；
- 不属于控制台主机的初始化、部署和注册表细节。

文中的“必须”表示实现必须满足的条件；“不得”表示禁止行为；“可以”表示允许的实现选择。未描述的行为不应由实现自行赋予语义。

## 1. 术语

| 术语 | 含义 |
|---|---|
| 控制台 | 一个控制台会话，包括它的输入对象、输出对象、进程、句柄和 I/O 状态。一个控制台只有一个逻辑上的 server 对象。 |
| ConDrv | Windows 控制台内核驱动；客户端控制台句柄的请求通过它到达 server 对象。 |
| server 对象 | `\Device\ConDrv\Server` 代表的控制台请求对象；每个控制台有一个逻辑 server 对象。 |
| 控制台主机 | 持有并使用 server 对象句柄、处理 ConDrv 控制台请求并为控制台程序提供服务的进程。一个控制台可以由多个控制台主机进程（例如 handoff 前后的进程）分别持有同一 server 对象的句柄并处理。 |
| server 句柄 | 指向 `\Device\ConDrv\Server` 对象的进程内句柄。一个 server 对象可以同时有多个进程内句柄，也可以由多个控制台主机进程持有并处理；它不是客户端程序的控制台输入/输出句柄。 |
| HPCON | `CreatePseudoConsole` 返回的伪控制台句柄；只用于直接 ConPTY 模式，不是 server 句柄。 |
| 客户端进程 | 使用控制台句柄、通过 ConDrv 与控制台主机交互的进程。 |
| 控制台句柄 | 控制台主机为客户端进程返回的 `\Input` 或 `\Output` 句柄；客户端通过它们访问控制台输入/输出对象并提交对应的 API 请求。 |
| 引用句柄 | 相对 server 句柄创建的 `\Reference` 句柄，用于把一个进程绑定到控制台。 |
| 源 server 句柄 | ConDrv 或另一个控制台主机已经打开、准备交给当前控制台主机使用的 server 句柄。 |
| CONNECT | 客户端进程第一次使用控制台时，由 ConDrv 生成并发往控制台主机的 `CONSOLE_IO_CONNECT` 请求。 |
| 请求消息 | 通过 server 句柄收发的一条 ConDrv 请求，包含 `CD_IO_DESCRIPTOR`、固定消息体和可选的变长输入/输出。 |
| 完成消息 | 一条请求的完成结果，包含 `CD_IO_COMPLETE`、状态、信息量和可选的输出位置。 |
| pending | 请求已收到但暂时不能完成，等待输入、输出条件或生命周期事件。 |
| 进程记录 | 控制台主机为一个已连接的控制台客户端进程维护的连接记录：客户端进程 ID、进程组、该进程拥有的控制台句柄和等待请求。它不是操作系统进程对象。 |
| 输入对象 | 保存控制台输入状态和输入队列的对象；支持输入记录读写、键盘/鼠标/焦点/窗口尺寸输入，以及原始输入读取。每个控制台只有一个输入对象。 |
| 输出对象 | 保存控制台屏幕缓冲区、光标、属性、窗口等输出状态的对象；支持字符输出、屏幕缓冲区读写和输出 API 操作。一个控制台可以有多个输出对象。 |
| 初始输出对象 | 首个进程连接时为控制台建立的默认输出对象；后续 `NEW_OUTPUT` 可以创建额外输出对象。 |
| 控制台 API 消息 | `CONSOLE_IO_USER_DEFINED` 请求体中的 `CONSOLE_MSG_HEADER` 和对应 API 描述。 |
| handoff | 一个控制台主机把尚未完成或已经建立的会话交给另一个控制台主机的过程。 |
| COM handoff | 通过 `IConsoleHandoff` 接口执行的 handoff。 |
| terminal handoff | 控制台主机通过 `ITerminalHandoff` 把显示会话交给终端实现。 |
| VT 输入管道 | 终端向控制台主机写入 VT 输入字节的管道。 |
| VT 输出管道 | 控制台主机向终端写出 VT 输出字节的管道。 |
| 信号管道 | 终端或控制台创建方向控制台主机发送 resize、clear、show/hide 等信号的管道。 |

## 2. 基本概念

### 2.1 一个控制台一个 server 对象

每个控制台有一个逻辑上的 server 对象，即 `\Device\ConDrv\Server`。控制台主机通过指向该对象的 server 句柄接收 ConDrv 请求并提交完成结果。控制台唯一的是这个 server 对象；server 句柄是进程内句柄值，同一个 server 对象可以有多个句柄。

同一个 server 对象可以由多个进程各自持有句柄并处理：

- 父进程可以保留一个 server 句柄，子进程可以继承另一个句柄；
- COM handoff 前，原控制台主机和一个接管方可以同时持有同一 server 对象的句柄；
- IConsoleHandoff 激活的新控制台主机在接管后使用同一 server 对象继续处理请求；
- 一个控制台不会因为 server 句柄值不同或持有者不同而变成两个控制台。

server 句柄与客户端 `\Input`、`\Output` 句柄不同：

- server 句柄由持有它的控制台主机使用，接收请求并提交完成；
- `\Input`、`\Output` 由客户端进程使用，经由 ConDrv 转换成请求；
- 客户端进程不接收 server 句柄。

### 2.2 请求与完成

控制台主机通过 `DeviceIoControl(IOCTL_CONDRV_READ_IO)` 从 server 句柄读取请求。每条请求由以下部分组成：

- `CD_IO_DESCRIPTOR`：请求标识、进程、对象、功能号、输入大小、输出大小；
- 请求体：固定消息和可选的变长输入；
- 完成区域：主机填写状态和完成信息。

主机通过 `DeviceIoControl(IOCTL_CONDRV_COMPLETE_IO)` 提交完成结果。没有挂起的请求完成可以随下一次 `READ_IO` 提交；挂起请求必须使用独立的完成路径。

请求的功能号由 `CD_IO_DESCRIPTOR.Function` 给出。`CONSOLE_IO_USER_DEFINED` 表示请求体是一个控制台 API 消息，其 API 号由 `CONSOLE_MSG_HEADER.ApiNumber` 给出。

### 2.3 连接和对象句柄

CONNECT 请求为一个客户端进程建立控制台连接。主机为这个进程创建两个初始客户端句柄：

- `\Input`：指向控制台输入对象的对象句柄，用于原始输入读取、输入记录读写、控制台输入 API 和输入模式/状态操作；
- `\Output`：指向控制台输出对象的对象句柄，用于原始输出写入、屏幕缓冲区读写、控制台输出 API 和输出模式/状态操作。

这两个句柄不是“只读输入”和“只写输出”的单向流句柄。输入对象可以通过 `WriteConsoleInput` 写入输入记录；输出对象可以通过 `ReadConsoleOutput`、`ReadConsoleOutputCharacter`、`ReadConsoleOutputAttribute` 读取屏幕内容。句柄选择的是对象类型，不是操作方向。

后续 `CONSOLE_IO_CREATE_OBJECT` 可以为当前输入、当前输出或新的输出对象创建额外句柄（见 5.3）。每个句柄独立存在；关闭一个句柄不影响同一对象的其他句柄（见 17.3.8）。

`CONSOLE_IO_CLOSE_OBJECT` 关闭该进程持有的一个控制台句柄；它关闭的是句柄，不是整个对象。完整语义见 17.3.8。

`CONSOLE_IO_DISCONNECT` 移除该进程在控制台中的连接记录并使其控制台句柄失效；它不终止客户端操作系统进程。完整语义见 17.3.9。

### 2.4 启动的公共条件

任何启动模式都必须满足以下顺序：

1. 取得一个可用的 server 句柄；
2. 确保 server 对象已经登记输入可用事件（见 14.2）：未登记则创建并登记，接管已登记的 server 对象则复制已有事件并沿用登记；然后启动 ConDrv I/O；
3. 客户端进程第一次使用控制台时触发 CONNECT；
4. 处理 CONNECT，并为客户端进程创建初始 `\Input`、`\Output` 句柄；
5. 进入后续控制台 I/O。

这里的“登记输入可用事件”是指把 `InputAvailableEvent` 通过 `IOCTL_CONDRV_SET_SERVER_INFORMATION` 写入 server 对象，使 ConDrv 能在请求/消息就绪或输入队列状态变化时置位它。这个事件是控制台主机的唤醒信号，不是客户端输入队列，也不是客户端句柄。启动路径如果还没有登记事件，就创建事件并登记；如果接管的是已登记该事件的 server 对象，就复制已有事件句柄并沿用该登记，不能为同一个 server 对象再登记第二个事件。

这里的“触发 CONNECT”不是客户端程序调用一个名为 CONNECT 的函数，也不是控制台主机要求客户端发起的动作。客户端程序只执行普通的控制台操作；当它第一次通过已经获得或继承的控制台句柄使用控制台时，ConDrv 生成 `CONSOLE_IO_CONNECT` 请求，携带进程和启动信息，并把它交付给控制台主机。控制台主机在第 4 步处理的就是这条请求。

各模式的区别只有 server 句柄的来源、CONNECT 是否已经完成，以及由谁启动客户端程序。第 3 节按模式说明这些差异；第 16 节给出完整流程。

这些阶段涉及的 NT/Win32 调用是 `NtCreateFile`（创建/打开 server 对象和客户端对象）、`DeviceIoControl`（通过 server 句柄收发 ConDrv 请求）和 `DuplicateHandle`（复制标准错误句柄）；需要由主机启动客户端时还会使用 `CreateProcessW`。完整函数原型和每个参数的取值统一在 17.6，正文只描述各调用的用途和重点参数。

## 3. server 句柄

### 3.1 创建 server 句柄

控制台程序必须在控制台已经存在之后才能执行。取得 server 句柄是建立控制台的前提：没有指向 server 对象的句柄就不能开始处理该控制台的 CONNECT，也不能为该控制台的客户端程序提供输入/输出句柄。

需要本进程自己取得 server 句柄时，调用 `NtCreateFile` 打开 `\Device\ConDrv\Server` 对象。重点是对象名、根目录、访问权限、共享方式和打开方式；每个参数的详细取值见 17.6.1。

`NtCreateFile` 返回的进程内句柄就是 server 句柄。它不是控制台程序的输入或输出句柄，也不是 `\Reference` 句柄。

### 3.2 客户端进程的创建方式

客户端进程的创建者随模式不同：

- 直接窗口：控制台主机创建客户端进程（3.2.1）；
- 直接 ConPTY：调用方创建客户端进程并绑定到 HPCON（3.2.2）；HPCON 只用于 ConPTY；
- DefTerm：客户端进程由系统创建，控制台主机不调用 `CreateProcessW`（3.4）；
- COM 接管：控制台主机被激活时客户端进程已经存在（3.5）。

#### 3.2.1 控制台主机创建客户端进程

完整调用签名见 17.6.2。

用于控制台主机自己创建首个客户端程序的模式。主机必须：

1. 以 server 句柄为根目录，用 `NtCreateFile` 创建：
   - `\Reference` 句柄；
   - `\Input` 句柄；
   - `\Output` 句柄。
2. 把 `\Input` 和 `\Output` 句柄标记为可继承。`\Reference` 通过 `STARTUPINFOEXW` 的进程属性传递（见 4.1.1），不要求子进程直接继承该句柄值。
3. 复制一份 `\Output` 句柄作为标准错误句柄。
4. 用 `STARTUPINFOEXW` 设置标准输入、标准输出和标准错误句柄；具体字段值见 17.6.2。
5. 用 `UpdateProcThreadAttribute` 设置标准句柄列表和控制台 reference 属性；属性值见 17.6.2。
6. 调用 `CreateProcessW` 创建客户端，继承标准句柄并使用扩展启动信息；具体参数见 17.6.2。
7. 子进程启动后，`\Input`、`\Output`、错误句柄由子进程使用。主机不得关闭仍需用于子进程的句柄；主机必须保留自己的 server 句柄和控制台状态，直到会话结束。
8. 控制台程序在第一次使用控制台时由 ConDrv 产生 CONNECT；控制台主机按第 5 节处理该请求。

`CreateProcessW` 的完整参数值、直接启动时的标准参数表、`UpdateProcThreadAttribute` 的属性值和属性列表初始化方式见 17.6.2。直接窗口启动中，关键值是标准句柄、`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 和 `PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE`。

#### 3.2.2 直接 ConPTY：调用方创建客户端进程

直接 ConPTY 是客户端进程的一种创建方式，也是唯一使用 HPCON 的启动方式。控制台主机由 `CreatePseudoConsole` 启动；客户端进程由调用方用 `CreateProcessW` 创建，并通过 `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` 绑定到 HPCON。DefTerm 和 COM 接管都不使用 HPCON。

调用方创建客户端进程的步骤：

1. 通过 `CreatePseudoConsole` 取得 HPCON；HPCON 表示伪控制台连接，不是 server 句柄，也不是普通客户端控制台句柄；
2. 使用 `STARTUPINFOEXW` 和 `STARTUPINFO`，并设置 `EXTENDED_STARTUPINFO_PRESENT`；
3. 用 `UpdateProcThreadAttribute` 设置 `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE`；具体参数见 17.6.2；
4. 调用 `CreateProcessW` 创建客户端；具体参数见 17.6.2；
5. 子进程通过该属性连接到伪控制台，不使用继承的 server 句柄作为标准句柄。

直接 ConPTY 模式下，server 句柄由控制台主机的创建者持有并传给主机；控制台主机不使用 server 句柄创建客户端的标准输入/输出句柄。该模式的 server 句柄来源见 3.7，完整启动流程见 16.5。

### 3.3 server 句柄生存期

server 句柄的生存期从它被本进程取得开始，到控制台主机结束该会话为止。具体取得方式按模式不同。

进程退出时，操作系统关闭该进程所有未关闭的句柄；即使实现没有显式清理，server 句柄也会随进程退出关闭。主机在会话结束前必须保持自己使用的 server 句柄有效，不得提前关闭。

复制或继承得到的 server 句柄是同一 server 对象的独立进程内句柄值；关闭其中一个句柄不关闭其他句柄。最后一个引用关闭后，该 server 对象不再有可用句柄。

### 3.4 DefTerm 模式：系统传入的 server 句柄

DefTerm 模式用于系统启动控制台主机并传入一个已经打开的 server 句柄。

- server 句柄由系统/ConDrv 在启动控制台主机之前打开；
- 系统把该句柄的进程内数值作为命令行参数传给控制台主机（形式是 `0x...`）；
- 该句柄已经存在于控制台主机的进程句柄表中；主机不得把命令行数值当成“重新打开”的对象；
- 主机从命令行取得这个句柄并接管其生存期；
- 主机结束这次控制台会话时关闭该句柄。

该句柄的来源是 ConDrv；不是 COM handoff，也不是 `CreatePseudoConsole` 创建的句柄。

### 3.5 COM 模式：handoff 传入的 server 句柄

COM 模式下，控制台主机由 `-Embedding` 形式的 COM 入口启动，server 句柄由 `IConsoleHandoff::EstablishHandoff` 传入。

- 调用方是发起 handoff 的控制台主机；
- `EstablishHandoff` 的 `server` 参数是一个已经打开的 server 句柄；
- 调用方在 `EstablishHandoff` 返回后释放自己交给新主机的原始句柄；新主机必须复制自己需要保留的句柄；
- 新主机的复制句柄从 handoff 返回开始，到它结束这次会话为止；
- handoff 调用方和新主机可以同时持有同一个 server 对象的不同句柄值。

调用方把 `server` 参数交给新主机。`EstablishHandoff` 返回后，调用方仍按自己的生命周期持有和关闭原始句柄；新主机必须复制出自己需要的句柄，并在自己的会话结束前保持该复制句柄有效。若不复制，调用方关闭原始句柄会使新主机失去该 server 对象的句柄。

COM handoff 的新主机是否接收已经完成的 CONNECT、还是继续处理尚未完成的 CONNECT，由具体路径决定，见第 16 节。本节只规定 server 句柄的来源和生存期。

### 3.6 直接窗口模式：主机自己创建的 server 句柄

直接窗口模式下，控制台主机启动时没有任何外部 server 句柄。

1. 主机打开 `\Device\ConDrv\Server`，创建自己的 server 句柄；
2. 主机创建输入可用事件并通过 `IOCTL_CONDRV_SET_SERVER_INFORMATION` 登记；
3. 主机按 3.2.1 创建首个客户端进程；
4. 主机保留 server 句柄，直到窗口会话结束。

这个模式的 server 句柄由本进程创建，因此没有外部传递或复制步骤。主机必须自己保证 socket/端点创建失败时不会启动客户端进程。

### 3.7 直接 ConPTY 模式：调用方创建并传入的 server 句柄

直接 ConPTY 模式下，`CreatePseudoConsole` 或等价调用方负责创建 server 句柄和 引用句柄：

- 调用方打开 `\Device\ConDrv\Server`，得到 server 句柄；
- 调用方打开 `\Reference`，得到 引用句柄；
- 调用方创建信号管道和 VT 输入/输出管道；
- 调用方继承 server 句柄，把它的数值通过 `--server` 形式的参数传给控制台主机；
- 控制台主机从继承的 server 句柄和标准输入/输出/信号句柄启动；
- 调用方保留自己的 server 句柄；控制台主机持有继承得到的 server 句柄；
- 关闭 `HPCON` 时，调用方释放自己的 server 句柄和 引用句柄；控制台主机结束时释放继承的 server 句柄；
- 调用方另外用 `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` 创建控制台程序，控制台程序不继承 server 句柄。

该模式的 server 句柄只在创建伪控制台的进程和控制台主机之间传递；它不传给控制台程序。

## 4. 其他控制台句柄

本节描述客户端进程使用的其他控制台句柄：`\Reference`、`\Input`、`\Output`。`\Reference` 由 server 句柄打开；`\Input` 和 `\Output` 由 CONNECT 或 `CONSOLE_IO_CREATE_OBJECT` 返回。它们不是 server 句柄，也不能完成控制台主机的请求。

### 4.1 `\Reference`

`\Reference` 是相对 server 句柄创建的引用对象。

- 创建方式：`NtCreateFile`，对象名为 `\Reference`，`OBJECT_ATTRIBUTES` 的根目录为 server 句柄；
- 用途：通过 `PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE` 把一个新进程绑定到指定的控制台；
- 不作为输入或输出数据通道；客户端控制台 API 通过 `\Input`、`\Output` 和 `\Reference` 建立连接；
- 直接窗口模式中，控制台主机在调用 `CreateProcessW` 前创建 `\Reference`，并把其值放入进程属性；`CreateProcessW` 成功后，主机可以关闭自己的 `\Reference` 句柄，子进程持有的引用仍然有效；
- 直接 ConPTY 模式中，`CreatePseudoConsole` 创建并持有 `\Reference`，该引用保存在返回的 `HPCON` 中；`ReleasePseudoConsole` 可以释放该引用，`ClosePseudoConsole` 在释放 `HPCON` 时关闭剩余对象；
- COM handoff 中，`ITerminalHandoff` 的目标终端使用 引用句柄绑定控制台程序进程；其生命周期由 handoff 调用和进程绑定关系管理；
- `\Reference` 与 server 句柄是不同对象。关闭 `\Reference` 不等于关闭 server 句柄。

#### 4.1.1 通过进程属性传递

“通过进程属性传递”不是把 `\Reference` 当作继承句柄传给子进程，也不是通过命令行或环境变量传递。这里的“进程属性”指 `STARTUPINFOEXW.lpAttributeList` 指向的进程创建属性列表（`PROC_THREAD_ATTRIBUTE_*`），不是进程对象自身的属性。传递时在 `CreateProcessW` 的该属性列表中放入 `\Reference`：

1. 用 `InitializeProcThreadAttributeList` 创建属性列表；
2. 用 `UpdateProcThreadAttribute` 设置 `PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE`，`lpValue` 指向保存 `\Reference` 句柄值的 `HANDLE`，`cbSize` 为 `sizeof(HANDLE)`；
3. 把属性列表放入 `STARTUPINFOEXW.lpAttributeList`，并让 `CreateProcessW` 使用 `EXTENDED_STARTUPINFO_PRESENT` 创建子进程。

子进程通过这条进程创建属性获得控制台 reference 绑定；它不要求 `\Reference` 句柄被设为可继承，也不要求把该句柄加入 `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`。`CreateProcessW` 成功后，子进程的控制台绑定不再依赖父进程的 `\Reference` 句柄继续存在，父进程可以关闭自己的句柄。完整参数值见 17.6.2。

### 4.2 `\Input`

`\Input` 是 控制台主机返回给客户端进程的控制台输入句柄。

- 创建方式和句柄值由处理 `CONSOLE_IO_CONNECT` 的控制台主机产生；
- 它指向控制台输入对象；
- 客户端用它进行原始输入读取、输入记录读写（包括 `WriteConsoleInput`）、控制台输入 API 调用和输入模式/状态查询；
- 每个客户端进程得到自己的 `\Input` 句柄；不同进程的句柄可以指向同一个输入对象；
- 输入句柄可以继承给同一个客户端进程的派生进程；父进程和子进程各自持有的句柄值独立；
- 客户端关闭 `\Input` 会产生 `CONSOLE_IO_CLOSE_OBJECT` 或进程断开时的清理；控制台主机不能在其他句柄仍使用同一输入对象时销毁该对象；消息语义见 17.3.8、17.3.9；
- CONNECT 的 `CD_CONNECTION_INFORMATION.Input` 返回这个句柄值。

### 4.3 `\Output`

`\Output` 是 控制台主机返回给客户端进程的控制台输出句柄。

- 它指向控制台当前输出对象；
- 客户端用它进行原始输出写入、屏幕缓冲区读写、控制台输出 API 调用和输出模式/状态操作；
- 每个客户端进程有自己的 `\Output` 句柄；不同句柄可以指向同一个输出对象，也可以指向不同的输出对象；
- CONNECT 的 `CD_CONNECTION_INFORMATION.Output` 返回这个句柄值；
- 创建额外输出句柄使用 `CONSOLE_IO_CREATE_OBJECT` 的 `CURRENT_OUTPUT` 或 `NEW_OUTPUT` 对象类型；
- 关闭一个输出句柄只关闭该句柄，不关闭其他输出句柄或输出对象。

### 4.4 标准错误句柄

标准错误句柄不是控制台主机创建的独立对象。启动客户端进程的代码通常把 `\Output` 句柄复制一次，写入 `STARTUPINFO.hStdError`。

这个复制句柄：

- 指向同一个 `\Output` 对象；
- 可以被客户端独立关闭；
- 不产生额外的控制台输出对象；
- 不是 `CD_CONNECTION_INFORMATION` 的一部分。

### 4.5 句柄来源和生存期

| 句柄 | 来源 | 创建者 | 使用者 | 关闭时机 |
|---|---|---|---|---|
| server 句柄 | `NtCreateFile(\Device\ConDrv\Server)`、继承或 handoff | 系统、本进程、调用方或原控制台主机 | 控制台主机 | 会话结束或进程退出 |
| `\Reference` | 相对 server 句柄打开 `\Reference` | 控制台主机或 ConPTY 创建者 | 客户端附着的进程/终端绑定 | 创建者关闭自己的句柄；客户端退出或 HPCON 释放后结束 |
| 初始 `\Input` | `CONSOLE_IO_CONNECT` 返回 | 控制台主机 | 初始客户端进程 | 客户端关闭或进程断开 |
| 初始 `\Output` | `CONSOLE_IO_CONNECT` 返回 | 控制台主机 | 初始客户端进程 | 客户端关闭或进程断开 |
| 额外 `\Input`/`\Output` | `CONSOLE_IO_CREATE_OBJECT` 返回 | 控制台主机 | 请求创建它的客户端进程 | 该句柄关闭或进程断开 |
| 标准错误句柄 | `DuplicateHandle(\Output)` | 启动客户端进程的代码 | 客户端进程 | 客户端关闭或进程退出 |

控制台主机必须在自己的 server 句柄有效期间保持输入/输出对象和客户端连接状态有效。客户端关闭一个句柄时，控制台主机收到 `CONSOLE_IO_CLOSE_OBJECT`，据此仅移除该句柄（见 17.3.8）；客户端进程退出时，控制台主机收到 `CONSOLE_IO_DISCONNECT`，据此移除该进程的控制台连接记录（见 17.3.9）。两者都不等同于终止客户端操作系统进程。

## 5. 控制台连接

### 5.1 连接消息

控制台连接使用以下顶层 `CD_IO_DESCRIPTOR.Function`：

| Function | 消息 | 用途 |
|---|---|---|
| `CONSOLE_IO_CONNECT` | CONNECT | 建立进程与控制台的连接并返回初始句柄 |
| `CONSOLE_IO_DISCONNECT` | DISCONNECT | 移除该进程的控制台连接记录并失效它的句柄（见 17.3.9） |
| `CONSOLE_IO_CREATE_OBJECT` | CREATE_OBJECT | 创建额外输入/输出句柄或新输出对象 |
| `CONSOLE_IO_CLOSE_OBJECT` | CLOSE_OBJECT | 关闭该进程持有的一个控制台对象句柄（见 17.3.8） |

请求的 `Process`、`Object` 字段由发送方标识发起请求的进程和目标对象；完成状态和完成信息由 控制台主机填写。

### 5.2 `CONSOLE_IO_CONNECT`

#### 5.2.1 请求

`CONSOLE_IO_CONNECT` 在客户端进程第一次使用控制台时由 ConDrv 生成，不是客户端程序直接调用的 API 或显式发送的命令。它的请求体是 `CONSOLE_SERVER_MSG`；客户端/控制台创建路径必须在请求中携带该结构。

`CD_IO_DESCRIPTOR` 中：

- `Function = CONSOLE_IO_CONNECT`；
- `Process` 标识发起连接的客户端进程；
- `Object` 标识发起连接的客户端线程；
- `InputSize` 至少包含 `CONSOLE_SERVER_MSG`；
- `OutputSize` 由协议发送方填写，控制台主机不以它作为 CONNECT 返回值容量。

`CONSOLE_SERVER_MSG` 的字段含义：

| 字段 | 含义 |
|---|---|
| `IconId` | 控制台图标资源标识 |
| `HotKey` | 控制台热键设置 |
| `StartupFlags` | `STARTF_*` 启动标志 |
| `FillAttribute` | 初始填充属性 |
| `ShowWindow` | 初始窗口显示方式 |
| `ScreenBufferSize` | 请求的初始屏幕缓冲区尺寸 |
| `WindowSize` | 请求的初始窗口尺寸 |
| `WindowOrigin` | 请求的初始窗口位置 |
| `ProcessGroupId` | 客户端进程组 |
| `ConsoleApp` | 客户端是否为控制台程序 |
| `WindowVisible` | 客户端是否请求可见窗口 |
| `TitleLength` / `Title` | 初始标题的长度和内容 |
| `ApplicationNameLength` / `ApplicationName` | 启动应用程序名称 |
| `CurrentDirectoryLength` / `CurrentDirectory` | 启动当前目录 |

#### 5.2.2 首个进程和后续进程

处理 CONNECT 时，控制台主机必须先在进程表中登记该进程。进程记录至少按客户端进程 ID 区分，并拥有该进程的等待状态。

CONNECT 可能来自该控制台的第一个进程，也可能来自后续进程。判断依据是该 server 对象是否已经接受过 CONNECT，而不是当前进程表中是否还有进程：

- 首个进程：该 server 对象尚未接受过 CONNECT；
- 后续进程：该 server 对象已经接受过 CONNECT。

这个状态在逻辑上属于该 server 对象的控制台会话，不是每个 server 句柄各自独立的属性；由当前处理 CONNECT 的控制台主机维护。它不是 CONNECT 请求中的字段，也不能从进程列表推导。控制台主机接受一条 CONNECT 后把该状态置为“已接受”，并保持到该控制台会话结束；进程表变空不会自动把状态复位。

handoff 路径必须根据交接内容初始化这个状态：

- 接管的是尚未接受的 CONNECT（例如 IConsoleHandoff 把首条 CONNECT 交给接管方处理），状态仍为“未接受”，接管方按首个进程处理；
- 接管的是已经接受、并带有已有初始 `\Input`/`\Output` 的连接，状态为“已接受”，后续 CONNECT 按后续进程处理。

交接时首条 CONNECT 是否已经完成，见 3.5；IConsoleHandoff 的待处理首条 CONNECT 见 16.2.3；COM 终端接管路径见 16.3.2。

即使所有程序都已断开，只要控制台会话仍由 `\Reference`、`HPCON` 或其他引用保持，该 server 对象之后收到的新 CONNECT 仍按后续进程处理。控制台输入/输出对象只在首个进程连接时建立，之后不因为首个程序退出而重建；具体生命期见 15.1。

##### 5.2.2.1 首个进程

处理首个进程的 CONNECT 时，控制台主机必须在同一次 CONNECT 处理中建立控制台 I/O 对象：

1. 创建输入对象；
2. 创建初始输出对象；
3. 建立进程记录和进程初始状态；
4. 为该进程创建初始 `\Input` 和 `\Output` 句柄；
5. 把这两个句柄的句柄值写入连接完成结果。

初始输入和输出句柄分别指向已经创建的输入对象和初始输出对象。输入对象保存控制台输入队列、输入模式和输入状态；初始输出对象保存初始屏幕缓冲区、光标、属性和窗口等输出状态。这里的输入对象是控制台唯一的输入对象；初始输出对象是首个连接建立的默认输出对象。二者都在首个 CONNECT 处理中由控制台主机建立，区别是输入对象没有对应的“新建输入对象”操作，而输出对象可以由 `CREATE_OBJECT(NEW_OUTPUT)` 继续创建。对象类型及创建规则见 5.3、17.1.6。

首个进程获得的是控制台主机为本次连接新建的初始句柄。首个程序的生命期和对象保留规则见 15.1。

##### 5.2.2.2 后续进程

本路径用于向已经建立的控制台加入后续客户端进程。除 CONNECT 的通用请求条件外，还必须满足：

- 该 server 对象已经接受过 CONNECT，连接状态为“已接受”；
- 首个进程建立的输入对象和初始输出对象仍然存在且有效（见 5.2.2.1、15.1）；
- 控制台主机能够为当前 CONNECT 标识的客户端进程创建新的初始 `\Input` 和 `\Output` 句柄。

满足这些条件时，控制台主机不重新创建输入对象和初始输出对象；它只登记新进程、为该进程创建一对指向现有对象的初始句柄，并返回连接信息。

后续进程及其初始句柄的处理规则见 15.2。

##### 5.2.2.3 两个初始客户端句柄

CONNECT 期间控制台主机为进程创建的“两个初始客户端句柄”是 `\Input` 和 `\Output`：

- `\Input` 是用 `NtCreateFile` 相对 server 句柄打开 `\Input` 得到的 ConDrv 客户端句柄，指向控制台输入对象；
- `\Output` 是用 `NtCreateFile` 相对 server 句柄打开 `\Output` 得到的 ConDrv 客户端句柄，指向控制台输出对象；
- 两个句柄的访问权限、共享方式按 17.6.1 的客户端句柄调用参数设置；
- 两个句柄值写入 `CD_CONNECTION_INFORMATION.Input` 和 `CD_CONNECTION_INFORMATION.Output`；
- 后续请求中的 `CD_IO_DESCRIPTOR.Object` 使用这些句柄值或由 CREATE_OBJECT 创建的其他句柄值；控制台主机根据句柄值找到对应的输入/输出对象；
- 每个进程有自己的初始句柄；一个进程不能把其他进程的初始句柄当作自己的初始句柄；不同进程的句柄可以指向同一个输入/输出对象；
- 初始句柄不是 server 句柄，也不是 `\Reference`。

直接窗口启动路径中，控制台主机在启动子进程前另行打开 `\Input`/`\Output` 句柄，并把它们作为标准输入/输出句柄放入 `STARTUPINFO.hStdInput`/`hStdOutput`。这些标准句柄与 CONNECT 返回的初始客户端句柄是不同的句柄值；实现必须分别记录它们的创建、所有权和关闭，不能因为对象名相同就把它们视为同一个句柄。两个句柄可以指向同一个输入/输出对象。具体创建和传入步骤见 3.2.1，标准错误句柄的复制见 4.4，句柄来源和关闭责任见 4.5，`CreateProcessW` 及进程属性参数见 17.6.2。

关闭其中一个句柄只影响该句柄对应的对象引用；控制台主机在仍有其他句柄或等待请求引用该对象时不能销毁对象。控制台主机必须在 CONNECT 完成结果和进程记录中保存初始句柄归属，以便进程断开时清理。

#### 5.2.3 完成结果

CONNECT 完成结果必须包含一个 `CD_CONNECTION_INFORMATION`：

| 字段 | 含义 |
|---|---|
| `Process` | 客户端进程 ID（PID）；后续请求使用同一个值 |
| `Input` | 初始 `\Input` 句柄值 |
| `Output` | 初始 `\Output` 句柄值 |

控制台主机的完成动作：

1. 设置 `CD_IO_COMPLETE.IoStatus.Status = STATUS_SUCCESS`；
2. 设置 `CD_IO_COMPLETE.IoStatus.Information = sizeof(CD_CONNECTION_INFORMATION)`；
3. 设置 `CD_IO_COMPLETE.Write.Data` 指向包含连接信息的缓冲区，`Write.Size = sizeof(CD_CONNECTION_INFORMATION)`；
4. 提交完成。

`CD_CONNECTION_INFORMATION.Process` 就是客户端进程 ID（PID）。后续请求在 `CD_IO_DESCRIPTOR.Process` 中使用同一个值，控制台主机用它找到该进程的进程记录，关联进程组、句柄和等待请求，并在 DISCONNECT 时清理该进程。它不是进程句柄，也不是进程组 ID。

如果完成提交失败，控制台主机必须撤销这次 CONNECT 创建的进程记录和句柄，不能把它们留给后续请求。

#### 5.2.4 DefTerm 模式的 CONNECT 处理

DefTerm 模式中，server 句柄由系统通过启动参数传入。处理 CONNECT 前，控制台主机根据 `CONSOLE_SERVER_MSG` 的可见窗口/启动标志决定是否尝试把会话交给默认终端实现。

- 不尝试 handoff 的静默路径：控制台主机自己处理 CONNECT，建立输入/输出对象和客户端句柄。
- 尝试 handoff 且被接受：原控制台主机把 server 句柄、输入可用事件、CONNECT 的 portable attach 信息和相关句柄交给接管方；原主机不再为该 CONNECT 建立进程记录或客户端句柄。接管方用收到的 server 句柄处理该 CONNECT。
- 尝试 handoff 但被拒绝或没有可用接管方：原控制台主机继续自己的本地处理路径处理 CONNECT。
- 无论走哪种路径，CONNECT 完成结果都必须满足 5.2.3；不能由原主机和接管方各提交一次。

### 5.3 `CONSOLE_IO_CREATE_OBJECT`

#### 5.3.1 请求

`CONSOLE_IO_CREATE_OBJECT` 的请求体是 `CD_CREATE_OBJECT_INFORMATION`：

| 字段 | 含义 |
|---|---|
| `ObjectType` | 要创建的输入/输出对象类型 |
| `ShareMode` | 句柄共享方式 |
| `DesiredAccess` | 请求的访问权限 |

`ObjectType` 取值：

| 值 | 名称 | 含义 |
|---|---|---|
| 1 | `CD_IO_OBJECT_TYPE_CURRENT_INPUT` | 创建指向当前输入对象的输入句柄 |
| 2 | `CD_IO_OBJECT_TYPE_CURRENT_OUTPUT` | 创建指向当前活动输出对象的输出句柄 |
| 3 | `CD_IO_OBJECT_TYPE_NEW_OUTPUT` | 创建新的屏幕缓冲区对象并返回其输出句柄 |
| 4 | `CD_IO_OBJECT_TYPE_GENERIC` | 按 `DesiredAccess` 选择当前输入或当前输出对象 |

协议没有 `NEW_INPUT` 类型。`CURRENT_INPUT` 和 `GENERIC` 只创建指向当前输入对象的新句柄，不创建新的输入对象；只有输出对象支持通过 `NEW_OUTPUT` 创建新对象。

`GENERIC` 类型的选择规则：

- 只请求 `GENERIC_READ` 时，创建当前输入句柄；
- 只请求 `GENERIC_WRITE` 时，创建当前输出句柄；
- 同时请求读写或没有可选择的访问类型时，不按当前输入/输出对象创建句柄，返回参数错误。

#### 5.3.2 处理步骤

1. 校验请求进程仍是当前控制台的客户端进程。
2. 校验 `ObjectType`、`DesiredAccess` 和 `ShareMode`。
3. 选择目标对象：
   - 当前输入：控制台的输入对象；
   - 当前输出：当前活动输出对象；
   - 新输出：新建输出对象；
   - generic：按 5.3.1 的访问规则选择当前输入或当前输出。
4. 为新句柄分配句柄记录，绑定目标对象和请求进程。
5. 把句柄值写入完成结果的 `IoStatus.Information`；不创建新的进程，也不修改其他句柄。
6. 提交完成结果。

新输出对象必须具有独立的输出对象状态和输出句柄；不能把当前输出对象的句柄别名当作新输出对象。

新增的句柄归请求进程所有，并由该进程后续通过 `CONSOLE_IO_CLOSE_OBJECT` 关闭。关闭新增句柄不影响已有输出句柄。

#### 5.3.3 DefTerm 模式的 CREATE_OBJECT 处理

DefTerm 模式没有改变 `CONSOLE_IO_CREATE_OBJECT` 的协议。CONNECT 被原主机接受时，由原主机处理后续 CREATE_OBJECT；CONNECT 被 handoff 接管时，由接管方处理后续 CREATE_OBJECT。CREATE_OBJECT 不重新执行 handoff，也不重新决定 CONNECT 归属。

## 6. `CONSOLE_IO_USER_DEFINED` 子消息

### 6.1 协议

`CONSOLE_IO_USER_DEFINED` 是顶层 `CD_IO_DESCRIPTOR.Function` 的一种。它表示请求体承载一个控制台 API 消息，而不是控制台连接或原始字节流消息。

请求体布局：

```text
偏移 0                      CONSOLE_MSG_HEADER
偏移 sizeof(CONSOLE_MSG_HEADER)    API 固定描述符（ApiMsg）
偏移 sizeof(CONSOLE_MSG_HEADER) + sizeof(ApiMsg)    可选输入数据
```

`CONSOLE_MSG_HEADER`：

| 字段 | 含义 |
|---|---|
| `ApiNumber` | API 号。高 8 位是层号，低 24 位是层内 API 序号。层号 1、2、3 分别对应一级、二级、三级控制台 API。 |
| `ApiDescriptorSize` | API 描述符大小。非零时不得大于请求体中可用的描述符大小，也不得大于请求携带的 API 消息大小；否则返回非法功能错误。 |

API 号的高 8 位由 `CONSOLE_FIRST_API_NUMBER(Layer)` 定义：`Layer << 24`。例如：

- `ConsolepGetCP` 属于第 1 层，低 24 位序号为 0；
- `ConsolepFillConsoleOutput` 属于第 2 层，低 24 位序号为 0；
- `ConsolepGetConsoleProcessList` 属于第 3 层。

`CD_IO_DESCRIPTOR.InputSize` 包含 `CONSOLE_MSG_HEADER`、API 固定描述符和可选输入数据。API 固定描述符必须完整；否则返回非法参数或非法功能错误。

`CD_IO_DESCRIPTOR.OutputSize` 表示客户端输出区大小，计量起点是 API 固定描述符起点，不包含 `CONSOLE_MSG_HEADER`。因此 API 固定描述符之后的输出容量为：

```text
max(0, OutputSize - sizeof(ApiMsg))
```

请求体超过本地固定消息大小的输入数据通过 `IOCTL_CONDRV_READ_INPUT` 读取；超过本地固定消息大小的输出数据通过 `IOCTL_CONDRV_WRITE_OUTPUT` 写回。固定 API 描述符和变长输出都属于同一个 API 输出区，不能用固定消息体大小代替客户端真实的输出容量。

API 处理结果有以下几种：

- **同步完成**：控制台主机在本次请求中填充 `CD_IO_COMPLETE` 和 API 描述符，然后提交完成；
- **挂起**：当前输入或输出条件不满足，控制台主机保存 API 消息和缓冲区，待条件满足后再完成；
- **错误完成**：控制台主机设置对应 NTSTATUS 和可选的输出描述符，不留下未完成的请求。

API 固定描述符和变长输出的具体字段、输出长度含义、错误条件由 0018 的 API 表和消息参考定义。控制台主机不得用固定消息体大小判断客户端缓冲区是否足够，也不得把未初始化的输出区返回给客户端。

### 6.2 API 定义位置

Layer 1/2/3 的已实现 API 表、消息结构、字段语义和前置/后置条件已移至 [0018-console_api.md](0018-console_api.md)。本节的 USER_DEFINED 外层协议仍按 6.1 和 6.3 处理。

### 6.3 API 通用实现规则

以下规则适用于 `CONSOLE_IO_USER_DEFINED` 中的 API 消息。

#### 6.3.1 消息校验

1. `InputSize` 必须至少包含 `CONSOLE_MSG_HEADER`。不足时返回 `STATUS_INVALID_PARAMETER`。
2. `ApiDescriptorSize` 非零时，必须不超过请求体容量，也不超过 `InputSize - sizeof(CONSOLE_MSG_HEADER)`。不满足时返回 `STATUS_ILLEGAL_FUNCTION`。
3. `ApiNumber` 的层号必须为 1、2 或 3，且层内序号必须在对应层已经定义的 API 范围内。未知 API 返回 `STATUS_INVALID_PARAMETER` 或 `STATUS_ILLEGAL_FUNCTION`。
4. API 固定描述符必须完整位于 `InputSize` 中。需要固定描述符的 API 如果 `InputSize` 不足，返回 `STATUS_INVALID_PARAMETER`。
5. 如果 API 需要固定描述符的输出，`OutputSize` 必须至少容纳该固定描述符。容量不足按该 API 的错误语义返回状态，不能用固定消息体容量判断。

#### 6.3.2 变长输入和输出

- API 固定描述符之后的输入数据由 `InputSize` 决定；超过本地消息大小的部分通过 `IOCTL_CONDRV_READ_INPUT` 读取。
- API 固定描述符之后的输出数据由 `OutputSize` 决定；超过本地消息大小的部分通过 `IOCTL_CONDRV_WRITE_OUTPUT` 写回。
- 输入数据容量不足以满足 API 需要的字段时，API 必须返回参数错误，不得读取请求体以外的数据。
- 输出容量不足时，按 API 约定返回 `STATUS_BUFFER_TOO_SMALL`、实际可写数量或部分结果；不能仅因本地固定消息体放不下而判定客户端容量不足。
- `ApiDescriptorSize` 只在 6.3.1 的请求校验中使用；API 固定描述符的实际大小由该 API 的消息类型决定。

#### 6.3.3 句柄和进程

- 请求的 `Process` 必须指向当前控制台的客户端进程；否则返回 `STATUS_INVALID_HANDLE` 或对应的进程错误。
- 带 `Object` 的 API 必须校验该对象句柄存在、属于当前客户端进程的句柄集合，并满足该 API 要求的输入或输出类型。
- API 不能接受已经被 `CONSOLE_IO_CLOSE_OBJECT` 关闭或已经因进程断开而清除的句柄。
- API 发现句柄类型不匹配时返回 `STATUS_INVALID_HANDLE`，不能把它当成默认输入或默认输出对象。

#### 6.3.4 完成和等待

- API 可以立即完成时，必须在控制台状态和完成结果一致的条件下填写 `CD_IO_COMPLETE`、固定描述符和实际输出信息；完成状态使用 NTSTATUS。
- API 不能立即完成时，返回 pending，并保存该请求的 API 消息、输入数据、输出缓冲区和 API 类型。不能只保存一个全局“最后 pending API”标志。
- pending API 的完成条件只能由该 API 对应的输入、输出、关闭、断开或控制事件触发；不能让另一个 API 的完成事件填充该请求。
- pending API 完成时必须先写大输出，再提交 `CD_IO_COMPLETE`。
- 一个 API 请求只能完成一次。完成提交失败不能把请求重新放回 pending。

#### 6.3.5 输出信息

- 固定 API 描述符返回给客户端时，`CD_IO_COMPLETE.Write.Data` 指向该描述符起点；变长输出只有在 API 定义需要时才是其连续数据。
- `CD_IO_COMPLETE.IoStatus.Information` 的含义由具体 API 定义，既可能是实际输出字节数，也可能是返回的句柄值；API 实现必须按该 API 的 ABI 填写。
- 大输出在完成前通过 `IOCTL_CONDRV_WRITE_OUTPUT` 写回；写回的偏移和长度从 API 描述符起点计算。
- API 的错误完成不得把未使用的输出区标记为有效输出。

#### 6.3.6 不支持或旧版 API

对 ABI 中定义但当前控制台不支持、或只对旧控制台版本有效的 API，控制台主机必须返回相应的不支持/非法功能状态。控制台主机不能把这些 API 当作成功的空操作，也不能为它们创建一个不会完成的 pending 请求。具体旧 API 的统一说明见 [0018-console_api.md](0018-console_api.md) §5。

### 6.4 伪窗口

伪窗口用于不需要可见控制台窗口的会话（伪终端/无窗口模式）。它不负责屏幕内容、渲染或终端窗口，只提供 `GetConsoleWindow` 所需的窗口对象以及可见性、关闭、owner 通知。

#### 6.4.1 创建

1. 注册一个隐藏窗口类。
2. 创建 `WS_POPUP` 顶层窗口，扩展样式为 `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP`。
3. 该窗口不设为 `HWND_MESSAGE`；它是不可见的顶层窗口。
4. 窗口的 `HWND` 作为控制台窗口端点使用。

#### 6.4.2 `GetConsoleWindow`

处理 `ConsolepGetConsoleWindow` 时，控制台主机把伪窗口的 `HWND` 写入 `CONSOLE_GETCONSOLEWINDOW_MSG`、`CONSOLE_GETCONSOLEWINDOW_MSG64` 的 `hwnd` 字段，并同步完成该 API。伪窗口的 `HWND` 在该窗口对象销毁前保持不变。

`GetConsoleWindow` 返回真实窗口会话的主窗口 `HWND` 或伪终端会话的隐藏伪窗口 `HWND`；两种情况下，API 的类型和返回方式一致。

#### 6.4.3 可见性

伪窗口的可见性状态不是控制台业务状态，只用于宿主/终端侧的通知。窗口显示/隐藏策略以及 `CSI 1 t`/`CSI 2 t` 的约定见 [0004-window-show-hide-policy.md](0004-window-show-hide-policy.md)；本节说明可见性信号和终端通知的处理。两个方向的机制不同：

- 终端或伪控制台创建方可以向信号管道写入 `PTY_SIGNAL_SHOWHIDE_WINDOW` 消息，由控制台主机接收；消息格式和处理见 9.2、9.3；
- 控制台主机通过 `ShowWindow` 改变伪窗口可见性；`WM_SHOWWINDOW` 更新可见状态，并置位可见性事件；
- 可见性变化后，控制台主机通过 VT 输出管道向终端发送 `CSI 1 t`（显示）或 `CSI 2 t`（隐藏）；这两个序列及显示/隐藏策略见 [0004-window-show-hide-policy.md](0004-window-show-hide-policy.md)；终端据此更新其窗口可见性；
- 这条主机到终端的通知走 VT 输出管道；VT 输出管道见 13.2；
- 可见性变化时，如果 server 对象上有未完成的读取等待（通常是阻塞中的 `READ_IO`），控制台主机必须取消该等待，使它从阻塞中返回并重新进入请求等待；该操作只影响 server I/O，不读取输入队列，也不修改屏幕缓冲区或控制台屏幕状态。

#### 6.4.4 owner 和激活

- 设置 owner 时，伪窗口把传入的 `HWND` 写入 `GWLP_HWNDPARENT`。
- `WM_ACTIVATE` 时，如果存在 owner 窗口，伪窗口把焦点交还给 owner。
- 这些操作不改变控制台输入队列，也不直接写控制台输出。

#### 6.4.5 关闭

收到 `WM_CLOSE` 时：

1. 置位关闭请求事件；
2. 取消当前阻塞的 server 对象 `READ_IO`；
3. 不直接销毁窗口对象，也不直接完成控制台请求。

关闭请求由控制台会话的关闭流程决定如何终止输入、输出和 server 对象；伪窗口自身只发出关闭请求，不直接完成控制台请求。

## 7. 进程列表

### 7.1 类型

查询进程列表使用 Layer 3 API `ConsolepGetConsoleProcessList`（`0x03000029`），请求消息为：

```c
typedef struct _CONSOLE_GETPROCESSLIST_MSG {
    OUT ULONG dwProcessCount;
} CONSOLE_GETCONSOLEPROCESSLIST_MSG, *PCONSOLE_GETCONSOLEPROCESSLIST_MSG;
```

- `dwProcessCount` 是 控制台主机返回的进程数量；
- 进程 ID 列表不是这个固定消息的成员，而是紧跟在 `CONSOLE_GETCONSOLEPROCESSLIST_MSG` 后面的变长输出数组；
- 列表元素类型是 `DWORD`（32 位进程 ID），每个元素 4 字节；
- 控制台主机必须把固定消息和列表分别视为固定描述符与变长输出，不能把两者合并到固定请求体内。

### 7.2 输出容量和返回值

客户端输出区容量由 `OutputSize` 给出，固定描述符后的列表容量为：

```text
capacity = max(0, OutputSize - sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG)) / sizeof(DWORD)
```

设当前控制台的进程数为 `total`：

- 如果 `capacity < total`：
  - `dwProcessCount` 写入 `total`；
  - 不写入部分进程列表；
  - 变长输出长度为 0；
  - `CD_IO_COMPLETE.IoStatus.Information = 0`。
- 如果 `capacity >= total`：
  - `dwProcessCount` 写入 `total`；
  - 在固定描述符之后写入 `total` 个 `DWORD` 进程 ID；
  - 变长输出长度为 `total * sizeof(DWORD)`；
  - `CD_IO_COMPLETE.IoStatus.Information = total * sizeof(DWORD)`。

控制台主机不能因为输出容量不足而只返回列表前缀并声称列表完整；容量不足时只需返回进程总数。

### 7.3 列表内容与顺序

进程列表包含当前连接到该控制台的客户端进程。CONNECT 成功登记进程后，该进程进入列表（见 5.2）；DISCONNECT 移除进程后，该进程离开列表（见 17.3.9）。除此之外的消息不改变进程列表。

控制台主机按进程最近加入列表的顺序输出：最新加入的进程先出现，较早加入的进程后出现。当前请求进程也在列表中。进程组信息不属于这个列表；需要按控制台进程组定向发送控制事件时，使用进程组 id 和 `CONSOLE_CTRLEVENT_MSG`，不能从进程列表推导进程组。

### 7.4 用途

`GetConsoleProcessList` 用于枚举同一个控制台连接的进程。客户端可以用它获得进程数量，并在输出容量足够时取得进程 ID 数组。控制台主机不需要为查询维护单独的快照或缓存；以查询执行时的进程表为准。

## 8. 控制事件和 `ConsoleControl`

### 8.1 API ABI

控制事件由 Layer 2 API `ConsolepGenerateCtrlEvent`（`0x02000001`）提交，请求消息为：

```c
typedef struct _CONSOLE_CTRLEVENT_MSG {
    IN ULONG CtrlEvent;
    IN ULONG ProcessGroupId;
} CONSOLE_CTRLEVENT_MSG, *PCONSOLE_CTRLEVENT_MSG;
```

- `CtrlEvent` 取值 `CTRL_C_EVENT`（0）或 `CTRL_BREAK_EVENT`（1）；其它值返回参数错误。
- `ProcessGroupId` 为 0 时选择当前控制台的全部进程；非 0 时只选择进程组 id 等于该值的进程。
- 非 0 `ProcessGroupId` 没有匹配进程组时，返回参数错误；控制台主机不能把这一请求静默当作成功。

控制台主机必须把事件交付到每个目标进程，而不是只修改当前请求或当前输入等待状态。

### 8.2 `ConsoleControl` 交付

函数原型见 17.6.5。

`ConsoleControl` 是 `user32.dll` 的导出函数，但没有对应的导入库符号，不能静态链接；调用方必须在初始化时动态取得函数指针。解析步骤和参数值见 17.6.8。

Windows 的控制事件通过 `user32!ConsoleControl` 交付到客户端进程：


控制事件使用 `ConsoleEndTask` 命令和 `CONSOLEENDTASK`。每个目标进程的字段值见 17.6.5。

同一个进程只接收一次该事件。进程组选择由 控制台主机根据 `ProcessGroupId` 和进程注册信息完成；`ConsoleControl` 的目标是单个进程。

### 8.3 控制事件的触发来源

控制事件有两类来源：

1. 客户端通过 `GenerateConsoleCtrlEvent` 提交的 `ConsolepGenerateCtrlEvent` API 消息；
2. 输入端识别到 Ctrl+C/Ctrl+Break，或者控制台终止路径产生 Ctrl+Close。

第一类走本节的 `CONSOLE_CTRLEVENT_MSG` API；第二类由产生事件的输入/终止路径选择目标进程，再通过同一 `ConsoleControl(ConsoleEndTask, ...)` 交付。

控制事件不是普通输入事件：它不作为 `INPUT_RECORD`（定义见 0018）进入输入队列，也不能由 `ReadConsoleInput` 读取。输入侧的 Ctrl+C/Ctrl+Break 处理可以同时终止等待中的输入请求，但控制事件本身的交付仍需面向目标进程执行。

### 8.4 handoff 中的控制事件

COM handoff 后，控制事件可能由原控制台主机或 handoff 接管方产生。接管方没有直接持有原控制台的 `ConsoleControl` 路由时，使用 handoff 信号管道传递：

```text
1 字节 code（ConsoleEndTask）
后接 CONSOLEENDTASKDATA
```

`CONSOLEENDTASKDATA`：

```c
typedef struct _CONSOLEENDTASKDATA {
    DWORD dwSize;
    DWORD ProcessId;
    ULONG ConsoleEventCode;
    ULONG ConsoleFlags;
} CONSOLEENDTASKDATA, *PCONSOLEENDTASKDATA;
```

信号管道接收方解析完整消息后，构造 `CONSOLEENDTASK` 并调用 `ConsoleControl(ConsoleEndTask, ...)`。每条消息对应一个目标进程；接收方必须按消息边界读取，不能用一次 `ReadFile` 把多条消息合并解析。

### 8.5 完成和控制事件的区别

`ConsolepGenerateCtrlEvent` 的完成结果表示控制台主机已经接受该控制事件请求；控制事件的实际接收者是目标进程。控制台主机不能在 API 完成结果中把尚未交付的进程当作已收到事件。控制事件交付失败按控制通道错误处理；不能用控制事件的失败替代控制台 API 的完成状态，也不能让同一个控制事件被 delivery 和 handoff 两条路径重复交付给同一进程。

## 9. ConPTY 信号管道

### 9.1 来源和生存期

ConPTY 信号管道由 `CreatePseudoConsole`/`ConptyCreatePseudoConsole` 创建：

1. 调用方创建一个匿名管道的两端；
2. 管道读端给控制台主机，作为控制台主机的信号输入；
3. 管道写端保存在 `HPCON` 中，由终端/控制台创建者使用；
4. 控制台主机在收到管道读端的 EOF 后进入会话终止流程；
5. `ReleasePseudoConsole` 释放 `HPCON` 中的 引用句柄，但不关闭信号管道写端；`ClosePseudoConsole` 关闭 `HPCON` 持有的全部句柄，写端关闭后读端得到 EOF。

信号管道独立于 server 句柄、VT 输入管道和 VT 输出管道。它不是 `CONSOLE_IO_RAW_WRITE`，也不承载控制台 API 消息。

### 9.2 消息格式

每条信号消息由以下两部分组成，没有长度字段：

```text
uint16_t Id        2 字节，小端
payload            Id 决定的固定长度
```

消息必须按完整消息读取；读端不能假设一次 `ReadFile` 返回一条或多条消息的任意组合。消息长度由 `Id` 决定，而不是由管道当前可读字节数决定。

| Id | 名称 | payload |
|---|---|---|
| 1 | `PTY_SIGNAL_SHOWHIDE_WINDOW` | `uint16_t`，非零显示，零隐藏 |
| 2 | `PTY_SIGNAL_CLEAR_WINDOW` | `uint16_t`，保留当前行标志 |
| 3 | `PTY_SIGNAL_REPARENT_WINDOW` | `uint64_t`，新的 owner `HWND` |
| 8 | `PTY_SIGNAL_RESIZE_WINDOW` | `uint32_t`，低 16 位为列数，高 16 位为行数 |

写端必须一次写入完整的 Id 和 payload。读取遇到未知 Id、截断 payload 或 Id 已读完但 payload 不完整时，应终止信号处理，不能把残留字节当成下一条消息。

### 9.3 处理

信号按完整消息处理：

1. 读取 2 字节信号 Id；
2. 按 Id 读取固定长度 payload；
3. 完整消息作为一条信号交给控制台会话处理；
4. 写端关闭使读端返回 EOF，控制台主机会话结束。

各信号的处理：

- `SHOWHIDE_WINDOW`：改变控制台主机内部的伪窗口可见性，不修改屏幕缓冲区；可见性变化随后由控制台主机通过 VT 输出通知终端（见 6.4.3）；
- `CLEAR_WINDOW`：清空控制台输出缓冲区；`keepCursorRow` 决定是否保留当前光标行；
- `REPARENT_WINDOW`：更新控制台主机内部窗口的 owner；
- `RESIZE_WINDOW`：修改控制台尺寸；只有实际产生窗口缓冲区尺寸事件时才通知输入等待队列；
- 未知 Id：按协议错误结束信号处理。

`RESIZE_WINDOW` 的宽度和高度都必须非零。尺寸变化必须同时更新输出缓冲区和控制台尺寸状态；不能只改变窗口大小而继续使用旧缓冲区尺寸。处理 resize 后产生输入事件时，按普通输入通知等待队列头部。

### 9.4 关闭

- 信号管道读端关闭：会话进入结束路径；不能在读端关闭后继续把信号回调交给已经销毁的会话。
- 信号管道写端关闭（通常由 `ClosePseudoConsole` 导致）：读端得到 EOF，控制台主机结束会话。
- 控制台主机停止信号读取时，必须先结束未完成的读取，并保证之后不再访问已经关闭的管道句柄或会话状态；不能用直接关闭管道代替取消未完成读取。
- 控制事件（Ctrl+C/Break/Close）不走本节的信号消息格式；它们由第 8 节的 `ConsoleControl` 或 handoff 控制事件通道交付。

## 10. `IConsoleHandoff`

### 10.1 接口

完整方法原型见 17.6.6。

`IConsoleHandoff` 的 IID 为 `E686C757-9A35-4A1C-B3CE-0BCC8B5C69F4`，继承 `IUnknown`；方法为 `EstablishHandoff`，完整签名见 17.6.6；方法参数值见 17.6.6。


`CONSOLE_PORTABLE_ATTACH_MSG` 只包含 CONNECT 的描述符字段，不包含 CONSOLE_SERVER_MSG 主体：

```c
typedef struct _CONSOLE_PORTABLE_ATTACH_MSG {
    DWORD IdLowPart;
    LONG IdHighPart;
    ULONG64 Process;
    ULONG64 Object;
    ULONG Function;
    ULONG InputSize;
    ULONG OutputSize;
} CONSOLE_PORTABLE_ATTACH_MSG;
```

`Function` 为 `CONSOLE_IO_CONNECT`，`IdLowPart`/`IdHighPart` 构成该 CONNECT 的 LUID，`Process` 是发起连接的控制台客户端进程 id，`Object` 是线程 id。`msg` 本身不携带启动信息；接管方必须使用 server 句柄和该 LUID 读取原始 CONNECT 主体。读取主体的 `CD_IO_OPERATION` 参数值见 17.6.6。

### 10.2 前条件

调用 `EstablishHandoff` 前：

- 发起 handoff 的控制台主机已经读到一条 `CONSOLE_IO_CONNECT`；
- 该 CONNECT 还没有被发起方接受或完成；
- 发起方持有有效的 server 句柄和输入可用事件；
- `msg` 的 `Function` 为 `CONSOLE_IO_CONNECT`；
- `msg` 的 LUID、Process、Object、InputSize、OutputSize 与未完成的 CONNECT 一致；
- 发起方提供 signal pipe 和 inboxProcess 句柄；
- `process` 不为空，且能够接收一个进程句柄。

接管方必须在 handoff 成功前取得自己所需对象的独立句柄；不能长期借用发起方的入参句柄。

### 10.3 流程

1. 发起方通过 COM 激活接管方的 `IConsoleHandoff` 对象。
2. 发起方准备 `CONSOLE_PORTABLE_ATTACH_MSG`，调用 `EstablishHandoff(server, inputEvent, &msg, signalPipe, inboxProcess, &process)`。
3. 接管方复制自己需要保留的 server 句柄、inputEvent、signalPipe 和 inboxProcess 句柄。
4. 接管方按自己选择的会话实现处理 `\Reference`。两条路径的分界是接管方选择的会话实现，不是客户端是否已经持有引用：
   - 窗口模式（条件：客户端已经持有原控制台主机建立的有效 `\Reference`）：不建立新的终端绑定。该 `\Reference` 在窗口启动时通过进程属性传给客户端（见 4.1.1），客户端继续持有这个绑定；接管方无需再创建 `\Reference` 句柄；
   - 终端模式（条件：接管方要调用 `ITerminalHandoff3::EstablishPtyHandoff`）：该接口需要一个 `reference` 参数（见 11.1、11.3）。接管方此时以 server 句柄为根，用 `NtCreateFile` 创建自己的 `\Reference`，并把它交给终端；即使客户端已有 `\Reference`，接管方也不持有那个进程内句柄，不能直接复用。
5. 接管方在需要客户端进程句柄时打开 `msg->Process` 标识的客户端进程；终端模式需要该句柄进行生命周期管理，窗口模式可以推迟到接受 CONNECT 时取得。
6. 接管方用 server 句柄和 `msg` 的 LUID 读取 CONSOLE_SERVER_MSG，取得窗口尺寸、标题、ShowWindow、进程组等启动信息。
7. 接管方选择自己的会话实现：
   - 窗口模式：建立窗口和输入源，完成 CONNECT，创建初始 input/output 句柄；
   - 终端模式：建立终端会话的 VT 管道和信号管道，完成 CONNECT，创建初始 input/output 句柄。
8. 接管方把 `CONSOLE_SERVER_MSG` 和客户端进程信息用于自己的会话初始化；后续 CONNECT/CREATE_OBJECT/USER_DEFINED 请求由接管方在取得 server 句柄后处理。
9. 接管方在 `*process` 中返回自己的进程句柄；该句柄至少具有同步权限。
10. 发起方在成功后不再处理这条 CONNECT，也不再为它创建进程记录或初始句柄；发起方等待返回的进程句柄结束，随后退出自己的 handoff 路径。

### 10.4 对象和生存期

| 对象 | 发起方的责任 | 接管方的责任 | 结束点 |
|---|---|---|---|
| `server` | 保持原始句柄有效直到调用返回；成功后不再处理该 server 对象的请求 | 复制并持有自己的 server 句柄 | 接管方会话结束 |
| `inputEvent` | 保持原始事件有效直到调用返回 | 需要保留时复制 | 接管方会话结束 |
| `msg` | 只在调用期间保证可读 | 必须复制需要的内容；不能在返回后继续引用 `msg` 指针 | 调用返回 |
| `signalPipe` | 保持原始管道句柄；发起方继续使用自己那一端 | 需要保留时复制 | handoff 生命周期 |
| `inboxProcess` | 保持原进程句柄有效直到调用返回 | 需要观察发起方进程时复制 | 接管方决定不再观察时 |
| `process` | 调用成功后拥有返回的进程句柄并关闭 | 返回自己进程的副本，不关闭返回给调用方的句柄 | 发起方等待/关闭 |
| CONNECT 主体 | 不能接受或完成 | 必须读取并接管 | 接管方会话结束 |

接管方不能把 `msg` 指针、发起方栈上的 `CONSOLE_PORTABLE_ATTACH_MSG` 或发起方的临时缓冲区保存到调用返回之后。

### 10.5 后条件

成功返回后：

- 接管方已经拥有独立 server 句柄；
- 接管方已经读取 CONSOLE_SERVER_MSG；
- CONNECT 的后续处理责任已经转给接管方；
- 发起方已经拿到接管方进程句柄；
- 发起方不会再次接受或完成同一条 CONNECT。

失败返回时：

- 发起方仍保有未完成的 CONNECT；
- 接管方必须释放本次调用中已经创建的句柄和对象，不留下对 server 对象或客户端的半初始化引用；
- 发起方可以继续自己的本地控制台路径，或按调用方策略终止 handoff。

`EstablishHandoff` 不能由发起方和接管方各完成一次同一条 CONNECT。所有权转移点在调用成功返回时确定，不能由两条路径分别提交完成。

## 11. `ITerminalHandoff`

### 11.1 接口

完整方法原型见 17.6.6。

控制台主机使用的当前接口是 `ITerminalHandoff3`，IID 为 `6F23DA90-15C5-4203-9DB0-64E73F1B1B00`，继承 `IUnknown`；方法为 `EstablishPtyHandoff`，完整签名见 17.6.6。


这里的 `server`/`client` 是进程句柄，不是 server 对象句柄；`in`、`out` 是终端返回的两条管道。所有方法参数和 `TERMINAL_STARTUP_INFO` 字段值见 17.6.6；类型定义见 17.4.2。

### 11.2 前条件

- 调用方提供一个有效的 `ITerminalHandoff3` 实现。
- 控制台主机持有 server 句柄、客户端进程句柄和 `\Reference` 句柄；
- 调用方已经创建 signal 管道，并保留读端；
- 控制台主机和客户端进程都知道本次会话；
- `in`、`out` 输出指针能够接收管道句柄；
- `startupInfo` 中的 BSTR 在调用期间有效。

### 11.3 流程

1. 控制台主机创建 signal 管道，保留读端，把写端作为 `signal` 传入。
2. 控制台主机创建 `\Reference` 句柄，作为 `reference` 传入。
3. 控制台主机取得自身进程和客户端进程的句柄，分别作为 `server`、`client` 传入。
4. 控制台主机准备 `TERMINAL_STARTUP_INFO`，调用 `EstablishPtyHandoff(&in, &out, signal, reference, server, client, &startupInfo)`。
5. 终端创建两条管道，并把句柄写入 `in`、`out`。
6. 终端接管显示和终端输入侧；控制台主机取得的管道按方向使用：
   - `in` 是终端输入管道：终端读取 VT 输出，控制台主机写入，对应控制台主机的 `vt_out`；
   - `out` 是终端输出管道：终端写入 VT 输入，控制台主机读取，对应控制台主机的 `vt_in`。
7. 控制台主机继续处理 ConDrv 的 CONNECT；终端 handoff 不从控制台主机接管 ConDrv 请求处理或 CONNECT 完成权。

### 11.4 对象和生存期

| 对象 | 所有权 | 生存期 |
|---|---|---|
| `in`（终端输入管道） | 调用返回后归控制台主机 | 控制台主机写入 VT 输出期间 |
| `out`（终端输出管道） | 调用返回后归控制台主机 | 控制台主机读取 VT 输入期间 |
| `signal` | 调用方保留读端；终端持有写端 | 会话信号传递期间 |
| `reference` | 调用方保留原句柄；终端持有自己的句柄或 COM 系统句柄 | 客户端控制台附件期间 |
| `server` 进程句柄 | 调用方保留；终端为会话持有需要的进程句柄 | 控制台主机进程存活期间 |
| `client` 进程句柄 | 调用方保留；终端持有用于监控客户端 | 客户端进程存活期间 |
| `startupInfo` | 调用方在调用期间持有 | 调用返回即结束 |
| `ITerminalHandoff3` 对象 | COM 调用方持有 | 至少覆盖本次方法调用 |

`in`/`out` 返回空句柄、只有一端有效或 HRESULT 失败时，控制台主机不得把不完整管道当作成功的 VT 会话。失败后终端应释放本次调用中已经创建、但未返回给调用方的句柄。

### 11.5 后条件

成功返回后：

- 控制台主机持有两条 VT 管道；
- 终端持有 signal、reference 以及必要的进程句柄；
- 终端显示/输入会话已经与该控制台连接；
- server 对象仍在控制台主机手中，CONNECT 的接受和完成仍由控制台主机负责；
- 控制台主机按 VT 输入和 VT 输出使用这两条管道，而不是把 server 句柄交给终端。

失败返回后：

- 控制台主机不能继续把终端管道作为有效会话使用；
- 只能按控制台主机的失败/回退策略处理原 CONNECT；
- 不得把已经部分创建的终端会话与另一个 handoff 结果同时保留。

## 12. VT 输入管道

### 12.1 管道方向

完整函数原型见 17.6.3。

VT 输入管道把终端产生的 VT 输入字节送到控制台主机。终端写管道，控制台主机读管道。

在直接 ConPTY 创建中，调用方用 `CreatePipe` 创建输入管道，把读端作为 `hInput` 传给 `CreatePseudoConsole`，终端保留写端。管道端点继承、`hInput` 的所有权和 `CreatePipe`/`CreatePseudoConsole` 的完整参数值见 17.6.3。

`ITerminalHandoff3` 路径中，终端通过 `out` 参数返回的“终端输出管道”是控制台主机读取的 VT 输入管道；方向映射见第 11 节。

### 12.2 终端写入

完整函数原型见 17.6.3。

终端使用 `WriteFile` 写入 VT 输入字节：


- 每次写入的是一段连续字节，不存在 VT 输入消息头或长度前缀；
- 写入内容由终端按当前控制台模式编码；管道只传递字节；
- `WriteFile` 可以只写入一部分，终端必须根据 `lpNumberOfBytesWritten` 继续写入剩余部分；
- 管道的读端一次 `ReadFile` 可以读到写入前缀的任意长度；写端不能依赖读端按单次 `WriteFile` 边界读取；
- 终端关闭输入管道写端后，控制台主机读到 EOF。

### 12.3 控制台主机读取

控制台主机从 VT 输入管道读取字节，并按 VT 输入处理该字节流。管道的读取边界不是输入边界：

- 一次读取可以包含文本、控制字符、多个 VT 序列，也可以只包含某个 UTF-8 序列或 VT 序列的前缀；
- 多字节 UTF-8 序列可以跨读取边界；
- 读取结果必须按连续的 UTF-8/VT 输入流处理，不能把每次读取当作完整输入事件；
- 输入的 ASCII 文本、非 ASCII 文本、按键序列和控制字符进入控制台输入路径；
- Ctrl+C、Ctrl+Break 和 Ctrl+Esc 等按键组合按输入模式处理；控制事件交付见第 8 节。

### 12.4 生命周期和结束

- 终端持有输入管道写端；写端关闭或终端进程退出使控制台主机在读取时得到 EOF；
- 控制台主机关闭自己的读端后，终端继续写入会遇到管道关闭错误；
- 控制台主机在 EOF 后必须结束 VT 输入，并使等待中的控制台读取请求按正常输入关闭/终止语义完成；
- 控制台主机停止 VT 输入读取时，必须先结束未完成的读取，不能继续访问已经关闭的管道句柄或输入状态；
- VT 输入管道的关闭不是 `CONSOLE_IO_DISCONNECT`；控制台主机仍必须执行会话关闭路径。client 的 `\Input`/`\Output` 句柄按第 4、5 节管理，其释放发生在会话关闭流程中，而不是由关闭 VT 输入管道这一动作直接完成。

## 13. VT 输出管道

### 13.1 管道方向

VT 输出管道把控制台主机产生的 VT 输出字节送到终端。控制台主机写管道，终端读管道。

在直接 ConPTY 创建中，调用方创建输出管道，把写端作为 `hOutput` 传给 `CreatePseudoConsole`，终端保留读端。管道端点继承、`hOutput` 的所有权和完整参数值见 17.6.3。

`ITerminalHandoff3` 路径中，终端通过 `in` 参数返回的“终端输入管道”是控制台主机写入的 VT 输出管道；方向映射见第 11 节。

### 13.2 控制台主机写入

完整函数原型见 17.6.3。

控制台主机使用 `WriteFile` 写入 VT 输出：


输出管道的写端按字节流写入：

- 输出内容是 UTF-8 编码的 VT 字节流，不包含消息头、长度字段或消息边界；
- 控制台 API、VT 响应、窗口可见性、模式切换、光标和屏幕变化最终都编码为这条字节流；窗口可见性使用 `CSI 1 t`/`CSI 2 t`，见 6.4.3、[0004-window-show-hide-policy.md](0004-window-show-hide-policy.md)；
- 输出可以是多个 VT 序列和文本块的连续字节流；
- 写入可以分批进行，终端不能依赖单个 VT 序列出现在同一次 `ReadFile` 中；
- `WriteFile` 可以只写入部分字节，控制台主机必须完成剩余写入；
- 终端读得慢时，写端可以阻塞；控制台主机不能通过丢弃输出或无限缓存来假装写入成功。

控制台主机建立的 ConPTY 输出会话会在开始时输出清屏、光标归位、Focus Event Mode、Win32 Input Mode 等初始化序列；设置了继承光标时还会请求光标位置。终端必须把这些视为普通 VT 输出，不得把它们当作独立的控制协议消息。

### 13.3 终端读取

完整函数原型见 17.6.3。

终端使用 `ReadFile` 从输出管道读取：


- `ReadFile` 可以一次返回任意数量的字节，不能要求每次返回完整文本行、转义序列或屏幕更新；
- 终端必须在连续读取之间保留 VT 解析状态；
- 输出字节中的 UTF-8 多字节序列可以跨读取边界；
- 读到 0 字节或管道关闭错误表示控制台主机端输出结束；
- 终端读到 EOF 后，不应继续假设控制台主机还会产生输出。

### 13.4 生命周期和关闭

- 终端关闭输出管道读端，或终端进程退出，使控制台主机的后续 `WriteFile` 遇到管道关闭错误；
- 控制台主机检测到输出管道关闭后，必须结束输出会话并停止使用该管道；不能把部分写入当作完整输出；
- 控制台主机关闭写端后，终端读到 EOF，不能再从该管道读取；
- 输出管道关闭和控制台信号管道关闭是不同的关闭来源：前者表示终端不再读取 VT 输出，后者表示终端不再发送窗口/尺寸等信号；两者都会进入会话结束路径，但不替代 CONSOLE_IO_DISCONNECT 协议；
- 输出管道关闭时，控制台主机必须仍按会话关闭路径处理客户端连接、控制事件和句柄释放，不能只释放自己的输出写端。

## 14. 控制台信号句柄

### 14.1 `InputAvailableEvent`

事件创建函数原型见 17.6.4；登记调用使用 17.6.1 的 `DeviceIoControl`。

控制台信号句柄是控制台主机登记的 `CD_IO_SERVER_INFORMATION.InputAvailableEvent`：

```c
typedef struct _CD_IO_SERVER_INFORMATION {
    HANDLE InputAvailableEvent;
} CD_IO_SERVER_INFORMATION, *PCD_IO_SERVER_INFORMATION;
```

它是 Windows 事件对象，不是 ConDrv 客户端句柄，也不是 ConPTY 信号管道。控制台主机调用 `CreateEventW` 创建事件；创建参数见 17.6.4。

控制输入队列非空和请求就绪都是通过置位该事件通知；输入队列读空或清空时复位。事件登记通过 `DeviceIoControl(IOCTL_CONDRV_SET_SERVER_INFORMATION, ...)` 和 `CD_IO_SERVER_INFORMATION` 完成，具体参数值见 17.6.1。

登记到 server 对象。每个 server 对象只在初始化时登记一次；不能对同一个 server 对象重复登记。

### 14.2 登记步骤

`CreateEventW` 只创建事件对象，不建立该事件与 server 对象的关联。登记是指向 server 对象提交 `IOCTL_CONDRV_SET_SERVER_INFORMATION`：

1. 按 17.6.4 创建一个未命名、手动复位、初始未置位的事件；
2. 把该事件句柄填入 `CD_IO_SERVER_INFORMATION.InputAvailableEvent`；
3. 对该 server 句柄调用 `DeviceIoControl`，使用 `IOCTL_CONDRV_SET_SERVER_INFORMATION`，输入缓冲区为该结构，输出缓冲区为空；完整参数值见 17.6.1；
4. 调用成功后，该 server 对象保存这个事件，之后由 ConDrv 置位它作为控制台主机的唤醒信号；
5. 同一 server 对象不能再次登记另一个事件。handoff 接管方复制发起方已登记的事件句柄并直接使用，不能重新调用该 IOCTL。

### 14.3 作用

这个事件是控制台主机的唤醒信号：

- 控制台主机没有立即取得请求时等待该事件；事件被置位后重新尝试处理 ConDrv 请求；
- ConDrv 在请求/消息就绪时通知该事件；
- 控制台输入队列从空变为非空时置位该事件；
- 输入队列被读空或清空时复位该事件；
- 事件表达的是“可能有工作可做”，不携带请求、输入记录或完成结果。

等待方只使用 `SetEvent`/`ResetEvent` 和等待函数，不能把事件值当作句柄、请求 ID 或错误状态。

### 14.4 创建和交接

创建负责方按启动模式确定：

- DefTerm 启动：系统传入 server 句柄后，控制台主机创建事件并登记；
- 直接窗口启动：控制台主机创建 server 句柄后创建事件并登记；
- 直接 ConPTY 启动：控制台主机入口创建事件并登记；
- COM handoff：发起方创建并登记事件，把 `inputEvent` 作为 `IConsoleHandoff` 的入参传给接管方；接管方复制并使用自己的事件句柄。

接管方不能复用未登记到同一 server 对象的另一个事件，也不能为已登记的 server 对象再登记第二个事件。COM handoff 返回后，如果接管方持有副本，发起方的原始句柄可以关闭，但接管方副本必须覆盖接管方等待 server 对象请求的整个期间。

### 14.5 生存期

- 事件对象由创建它的进程持有，控制台主机等待它时必须保持句柄有效；
- 事件句柄不能早于使用它的 wait 关闭；
- 会话结束后，控制台主机按自己的句柄管理关闭事件；
- 输入通道只保存事件的非拥有视图，不负责关闭事件；
- 事件关闭前必须结束对该事件的等待；不能在仍有等待使用该句柄时关闭或复用句柄；
- 事件不继承给控制台客户端；客户端控制台句柄是 `\Input`/`\Output`，不是这个事件。

### 14.6 与 ConPTY 信号管道的关系

`CD_IO_SERVER_INFORMATION.InputAvailableEvent` 是控制台主机的无数据唤醒事件；ConPTY 信号管道是传输 resize、clear、owner 等消息的字节管道。两者可以同时存在于同一会话，但用途和消息语义不同：

- 控制台信号句柄只通知“可能可以读取/处理”；
- ConPTY 信号管道包含 `PTY_SIGNAL_*` 消息和 payload；
- 不能通过等待 ConPTY 信号管道来替代等待 `InputAvailableEvent`；
- 也不能把 `InputAvailableEvent` 的置位解释为收到某个 resize 或 clear 信号。

## 15. 控制台程序生命期和控制台

### 15.1 控制台程序的生命期

控制台程序从它建立控制台连接开始参与控制台，到它的连接断开时结束参与。单个程序的生命期与控制台本身的生命期不是同一个概念：

- 控制台可以在控制台程序开始前已经存在；
- 控制台程序通过 `CONSOLE_IO_CONNECT` 加入控制台（见 5.2），通过 `CONSOLE_IO_DISCONNECT` 退出控制台（见 17.3.9）；
- 程序退出时，系统关闭该程序持有的控制台句柄，并通过 ConDrv 使该程序的连接断开；控制台主机收到断开后移除该进程的连接记录及其进程自有句柄，不终止该客户端进程；
- 一个程序退出只移除该程序及其句柄，不自动移除其他程序的进程记录或输入/输出句柄；
- 控制台程序不是 server 句柄的所有者；server 句柄由控制台主机持有；
- 程序的 `\Reference` 句柄或终端的 `HPCON` 可能保持控制台会话存活，因而“最后一个控制台程序退出”和“控制台会话结束”不能简单等同。

控制台的输入对象、输出对象和控制台状态在第一个程序建立连接时建立。第一个程序退出不自动重置这些对象；只要仍有其他控制台程序或其他引用保持控制台，后续请求继续使用同一个控制台对象。

当某个控制台程序断开时，控制台主机必须：

1. 从进程列表移除该进程；
2. 移除该进程通过 CONNECT 或 CREATE_OBJECT 获得的句柄；
3. 清理该进程在控制台中的等待请求和等待状态；
4. 保留其他进程的进程记录、句柄和共享控制台对象。

当进程列表为空时，不再有程序持有控制台的初始客户端句柄；控制台主机不得继续把这些已失效句柄发布为有效对象。若仍有 `\Reference` 或其他控制台引用保持会话，控制台主机可以继续存在；当最后一个这样的引用也被释放后，控制台主机结束会话并关闭 server 对象句柄。

### 15.2 追加控制台程序

同一个控制台可以接入第二个以及后续的控制台程序。追加程序通过同一个 server 句柄发送自己的 CONNECT：

- 不创建新的控制台，不重新创建控制台的输入对象和输出对象；
- 追加程序在进程列表中登记为独立进程，并获得自己的初始 `\Input`、`\Output` 句柄；
- 追加程序的初始句柄指向与控制台其他程序相同的输入/输出对象，但句柄值独立；
- 追加程序的 `ProcessGroupId` 可以指定进程组；没有指定时按该程序的进程 id 建立进程组；
- 追加程序可以读写同一个控制台状态，并受同一控制台模式、标题、屏幕缓冲区、代码页和进程组规则约束；
- 追加程序退出只移除它自己的进程记录和句柄；其他程序继续使用原控制台；
- 先加入的程序退出后，其他程序仍然是该控制台的成员；控制台不会因为最初程序退出而重建。

追加程序不能因为接入同一控制台就获得已有程序的控制台句柄。每个程序使用 CONNECT 返回的初始句柄或自己通过 CREATE_OBJECT 创建并拥有的额外句柄。

### 15.3 关闭顺序

控制台主机关闭控制台会话前，必须完成以下清理：

- 当某个程序断开时，控制台主机必须终止并完成该程序名下的 pending 读请求，按输入关闭/进程终止语义返回；这些请求不能继续挂起，也不能转给其他进程；
- 控制台主机移除该程序的进程记录和自有句柄后，这些句柄不能再接受新请求；
- 其他进程仍在时，控制台主机不能清除共享控制台对象或关闭它们的句柄；
- 控制台主机只有在进程列表为空且没有其他控制台引用时，才结束控制台会话并关闭 server 对象句柄。

pending 读请求属于发起它的客户端进程；请求进程断开后，其他进程不能接管该请求，也不能接收它的完成结果。

最终会话结束时，控制台主机关闭自己的 server 句柄、输入/输出对象引用和相关的控制台句柄；客户端进程持有的 `\Input`、`\Output` 句柄由客户端进程或句柄关闭流程结束，不由控制台主机代替客户端关闭。

## 16. 各启动模式流程

### 16.1 公共阶段

所有启动模式都按同一组阶段推进。模式的差异只体现在各阶段的承担者和已有对象。

| 阶段 | 必须满足的条件 | 结果 |
|---|---|---|
| 1. 取得 server 句柄 | 控制台必须有 server 对象 | 控制台主机获得一个有效的 `\Device\ConDrv\Server` 句柄 |
| 2. 登记信号句柄 | server 句柄已有效 | `InputAvailableEvent` 已登记，控制台主机可等待请求/输入就绪 |
| 3. 客户端进程存在 | 客户端进程已经由系统、控制台主机或调用方创建 | 客户端即将或已经发起 CONNECT |
| 4. 读取首条 CONNECT | 控制台主机收到 `CONSOLE_IO_CONNECT` 和 `CONSOLE_SERVER_MSG` | 控制台知道启动标题、可见性、尺寸、进程组等 |
| 5. 判定是否 handoff | CONNECT 尚未接受 | 可选地把会话交给默认终端/终端实现 |
| 6. 接受 CONNECT | CONNECT 尚未完成，且没有成功 handoff | 进程加入控制台，取得初始 `\Input`/`\Output` 句柄 |
| 7. 建立显示/终端连接 | 采用窗口、终端或 headless 会话 | 建立窗口、VT 管道或纯控制台会话 |
| 8. 处理后续 I/O | CONNECT 已完成 | 处理 CREATE_OBJECT、USER_DEFINED、断连和生命周期 |

阶段 4 到 6 之间最多有一个成功 handoff。CONNECT 一旦被一个控制台主机接受或完成，其他控制台主机不得再次接受或完成同一条 CONNECT。后续进程的 CONNECT 不重新执行 handoff，也不重新创建控制台。

阶段 7 的窗口或终端连接可以在接受 CONNECT 之前或之后建立：直接窗口和直接 ConPTY 可以先建立显示/终端载体，DefTerm 和 COM 路径也可以先接受 CONNECT 再建立/接管显示。阶段 1 到 6 是公共责任，阶段 7 的顺序由模式决定。

### 16.2 DefTerm 启动

DefTerm 的 server 句柄由系统通过进程启动参数传入。控制台主机不创建 server 句柄，也不通过 COM 创建该控制台。

#### 16.2.1 DefTerm silent 流程

适用条件：CONNECT 不要求可见控制台窗口，或者控制台主机所在的 Windows 会话不能显示 GUI。

- CONNECT 不要求可见控制台窗口包括：`CONSOLE_SERVER_MSG.WindowVisible` 为假（`CREATE_NO_WINDOW`），或者 `STARTF_USESHOWWINDOW` 置位且 `ShowWindow` 为 `SW_HIDE`、`SW_SHOWMINIMIZED`、`SW_MINIMIZE`、`SW_SHOWMINNOACTIVE`、`SW_FORCEMINIMIZE`；见 [0004-window-show-hide-policy.md](0004-window-show-hide-policy.md)；
- 会话不能显示 GUI 是指无法确认控制台主机当前位于可见的交互式用户会话：当前进程不在交互式用户会话中，或无法取得带 `WSF_VISIBLE` 的窗口站，或无法完成会话/窗口站查询。具体 Windows API 判定和参数值见 17.6.7。

1. 系统把已打开的 server 句柄交给控制台主机；
2. 控制台主机创建并登记 `InputAvailableEvent`；
3. 控制台主机读取首条 CONNECT；
4. `CONSOLE_SERVER_MSG` 不要求终端窗口，控制台主机不尝试 handoff；
5. 控制台主机登记客户端进程；
6. 控制台主机接受 CONNECT，创建初始 `\Input`/`\Output` 句柄并完成；
7. 控制台主机不创建窗口、不建立 VT 管道；
8. 客户端使用控制台 API；此模式没有外部终端，控制台主机没有 VT 输出目标。

此流程没有 IConsoleHandoff，没有 ITerminalHandoff，也没有客户端进程创建。

#### 16.2.2 DefTerm window 流程

适用条件：CONNECT 要求可见控制台窗口且当前会话允许 GUI（见 16.2.1），但默认终端 handoff 不可用或未被接受。

1. 系统把 server 句柄交给控制台主机；
2. 控制台主机创建并登记 `InputAvailableEvent`，读取首条 CONNECT；
3. 控制台主机检查 `CONSOLE_SERVER_MSG` 的可见性、ShowWindow 和会话环境；
4. 如果尝试 handoff 而 handoff 失败，或该路径不允许 handoff，控制台主机进入自己的窗口会话；
5. 控制台主机登记客户端进程，接受 CONNECT，创建初始 `\Input`/`\Output` 句柄；
6. 控制台主机按 CONNECT 的标题、尺寸、位置和窗口显示标志建立窗口；
7. 客户端继续使用既有进程和句柄；控制台主机不重新创建客户端；
8. 后续 I/O 同时更新控制台状态和窗口。

#### 16.2.3 DefTerm IConsoleHandoff 流程

适用条件：CONNECT 要求可见控制台窗口，当前会话允许 GUI（见 16.2.1），且存在接受 handoff 的 IConsoleHandoff 目标。

1. 系统把 server 句柄交给原控制台主机；
2. 原控制台主机创建并登记 `InputAvailableEvent`，读取首条 CONNECT；
3. 原控制台主机不先登记该 CONNECT 的进程；
4. 原控制台主机创建 handoff signal 管道，把自己的进程句柄和 `CONSOLE_PORTABLE_ATTACH_MSG` 交给目标；
5. 原控制台主机调用 `IConsoleHandoff::EstablishHandoff`；
6. 目标复制 server 句柄、inputEvent 和 signalPipe，读取 CONSOLE_SERVER_MSG，接管 CONNECT；
7. 目标按自己的会话实现处理后续 handoff：
   - 作为窗口会话接管：接受 CONNECT 并建立窗口；
   - 需要终端会话时：再调用 `ITerminalHandoff3`，取得 VT 管道和终端信号连接，然后接受 CONNECT；
8. 目标返回自己的进程句柄；
9. 原控制台主机等待该进程句柄，并从原路径退出；原控制台主机不再接受或完成这条 CONNECT。

如果 handoff 目标拒绝或失败，原控制台主机保留未完成的 CONNECT，并按自己的回退路径处理；它不能把一次失败调用中的部分对象当作成功接管。

### 16.3 COM 启动

COM 启动时，控制台主机进程由 COM 调用激活。控制台客户端进程已经存在，控制台主机不调用 `CreateProcessW` 创建首个客户端。

#### 16.3.1 COM 窗口流程

1. COM 启动的控制台主机进程注册 COM 入口并等待 `IConsoleHandoff` 调用；
2. 发起方调用 `EstablishHandoff`，传入 server 句柄、inputEvent、portable attach 信息、signalPipe、inboxProcess；
3. COM 启动的控制台主机复制 server 句柄/inputEvent/signalPipe，读取 CONSOLE_SERVER_MSG；
4. COM 启动的控制台主机返回自己的进程句柄；
5. COM 启动的控制台主机使用已读取的 CONNECT 进入窗口会话，接受 CONNECT，创建初始句柄；
6. COM 启动的控制台主机建立窗口；客户端继续使用原有进程和 `\Reference`；
7. 后续控制事件通过 handoff signal 管道或窗口控制路径处理。

#### 16.3.2 COM 的 ITerminalHandoff3 流程

1. COM 启动的控制台主机进程注册 COM 入口并等待 `IConsoleHandoff` 调用；
2. 发起方调用 `EstablishHandoff`，传入 server 句柄、inputEvent、portable attach 信息、signalPipe、inboxProcess；
3. COM 启动的控制台主机复制 server 句柄/inputEvent，创建 `\Reference`，打开客户端进程，并创建自己的 handoff signal 管道；
4. COM 启动的控制台主机读取 CONSOLE_SERVER_MSG；
5. COM 启动的控制台主机登记客户端进程，并根据 CONNECT 初始化会话尺寸；
6. COM 启动的控制台主机激活 `ITerminalHandoff3`，传入 signal 写端、reference、控制台主机进程句柄、client 进程句柄和 `TERMINAL_STARTUP_INFO`；
7. ITerminalHandoff3 返回两条 VT 管道；
8. COM 启动的控制台主机接受 CONNECT，创建初始 `\Input`/`\Output` 句柄并完成；
9. COM 启动的控制台主机返回自己的进程句柄；
10. COM 启动的控制台主机以已经建立的固定连接进入 ConPTY runtime，使用返回的 `vt_in`/`vt_out` 和 signal 管道处理后续 I/O；
11. 客户端进程仍由发起方创建；COM 启动的控制台主机没有创建新的控制台程序。

### 16.4 直接进入窗口模式

直接窗口模式中，控制台主机自己创建 server 句柄和首个客户端进程。

1. 控制台主机调用 `NtCreateFile` 创建 `\Device\ConDrv\Server`；
2. 控制台主机创建并登记 `InputAvailableEvent`；
3. 控制台主机启动窗口会话和请求循环；请求循环等待首条 CONNECT，但启动线程不等待 CONNECT；
4. 控制台主机创建 `\Reference`、`\Input`、`\Output` 和标准错误复制句柄；
5. 控制台主机调用 `CreateProcessW`，用 `STARTUPINFOEXW` 传入标准句柄、`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 和 `PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE`；
6. 客户端发起 CONNECT；
7. 控制台主机登记进程，应用 CONSOLE_SERVER_MSG，接受并完成 CONNECT，创建进程自己的初始 `\Input`/`\Output` 句柄；
8. 客户端继续使用启动时继承的标准句柄和自己的控制台句柄；控制台主机处理后续 I/O 并更新窗口。

直接窗口模式不执行 handoff。`CreateProcessW` 的 `\Reference` 通过进程属性传递（见 4.1.1），不通过继承的 server 句柄建立连接。

### 16.5 直接进入 ConPTY 模式

直接 ConPTY 模式中，调用方同时充当控制台创建者和客户端创建者。

1. 调用方创建 VT 输入/输出管道，并调用 `CreatePseudoConsole`/`ConptyCreatePseudoConsole`；该调用创建 server 句柄、`\Reference` 和 ConPTY signal 管道，并启动无窗口控制台主机；
2. 控制台主机启动时取得 CreatePseudoConsole 传入的 server 句柄和 signal 管道；
3. 控制台主机创建并登记 `InputAvailableEvent`；
4. 调用方使用 `HPCON` 和 `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` 创建客户端进程；
5. 客户端通过 HPCON 连接到 ConPTY；
6. 控制台主机读取首条 CONNECT，登记进程，接受并完成 CONNECT，创建初始 `\Input`/`\Output` 句柄；
7. 控制台主机不创建窗口，不执行 IConsoleHandoff/ITerminalHandoff；
8. 终端通过 VT 输入/输出管道与 ConPTY 通信，通过 ConPTY signal 管道发送窗口尺寸、清屏、owner 等信号；
9. `HPCON` 的 引用句柄和 signal 写端句柄由调用方持有；控制台主机不拥有客户端进程，也不调用 `CreateProcessW` 创建客户端。

### 16.6 模式共同点

- 首个 CONNECT 是控制台从“只有 server 句柄”进入“有控制台客户端”的唯一切换点；
- 第二个及后续 CONNECT 只把新进程加入既有控制台，不重新执行 handoff；
- 无论窗口、终端还是 headless，进程加入控制台后都通过初始 `\Input`/`\Output` 句柄和后续 CREATE_OBJECT 句柄交互；
- 窗口、终端和 headless 的区别只在显示/终端载体，不改变 CONSOLE_IO_CONNECT、CREATE_OBJECT、USER_DEFINED 的消息含义；
- 每种模式都遵守同一个 CONNECT 所有权规则：成功 handoff 后由接管方接受，未成功时由原控制台主机接受。

## 17. API 参考

### 17.1 ConDrv 核心类型

以下定义是控制台主机实际使用的 ConDrv ABI 类型。字段后的说明只描述控制台对它的使用方式；未使用的字段不定义额外语义。

#### 17.1.1 顶层请求头

```c
typedef struct _CD_IO_DESCRIPTOR {
    LUID Identifier;
    ULONG_PTR Process;
    ULONG_PTR Object;
    ULONG Function;
    ULONG InputSize;
    ULONG OutputSize;
    ULONG Reserved;
} CD_IO_DESCRIPTOR, *PCD_IO_DESCRIPTOR;
```

| 字段 | 控制台使用 |
|---|---|
| `Identifier` | 该请求的 LUID；完成、`READ_INPUT` 和 `WRITE_OUTPUT` 用它指向同一请求 |
| `Process` | 客户端进程 ID（PID）；CONNECT 时填写当前进程 PID，后续请求使用同一个值 |
| `Object` | CONNECT 时是发起连接的线程标识；输入/输出请求中是客户端控制台句柄值 |
| `Function` | 顶层操作码，取值见 5.1 和 17.1.2 |
| `InputSize` | 请求输入数据大小；CONNECT 包含 `CONSOLE_SERVER_MSG`，其它操作按操作定义 |
| `OutputSize` | 请求输出数据大小；用户定义 API 从 API 描述符起算，具体见 6.1 |
| `Reserved` | 控制台不使用；请求方必须保持为零值或 控制台主机忽略 |

控制台主机使用的顶层操作码：

| 值 | 名称 | 用途 |
|---|---|---|
| `0x01` | `CONSOLE_IO_CONNECT` | 建立进程连接并返回初始句柄（见 5.2） |
| `0x02` | `CONSOLE_IO_DISCONNECT` | 移除该进程的控制台连接记录（见 17.3.9） |
| `0x03` | `CONSOLE_IO_CREATE_OBJECT` | 创建额外输入/输出句柄或新输出对象（见 5.3） |
| `0x04` | `CONSOLE_IO_CLOSE_OBJECT` | 关闭一个客户端控制台对象句柄（见 17.3.8） |
| `0x05` | `CONSOLE_IO_RAW_WRITE` | 原始字节写入，按 WriteConsoleA 处理（见 17.3.10） |
| `0x06` | `CONSOLE_IO_RAW_READ` | 原始字节读取，按 ReadConsoleA 处理（见 17.3.10） |
| `0x07` | `CONSOLE_IO_USER_DEFINED` | 控制台 API 子消息 |
| `0x08` | `CONSOLE_IO_RAW_FLUSH` | 刷新输入缓冲区（见 17.3.11） |

#### 17.1.2 完成块

```c
typedef struct _CD_IO_BUFFER_DESCRIPTOR {
    PVOID Data;
    ULONG Size;
    ULONG Offset;
} CD_IO_BUFFER_DESCRIPTOR, *PCD_IO_BUFFER_DESCRIPTOR;

typedef struct _CD_IO_COMPLETE {
    LUID Identifier;
    IO_STATUS_BLOCK IoStatus;
    CD_IO_BUFFER_DESCRIPTOR Write;
} CD_IO_COMPLETE, *PCD_IO_COMPLETE;
```

| 字段 | 控制台使用 |
|---|---|
| `Identifier` | 必须与对应 `CD_IO_DESCRIPTOR.Identifier` 一致 |
| `IoStatus.Status` | 请求完成的 NTSTATUS；成功为 0，失败为负值 |
| `IoStatus.Information` | 完成所报告的字节数、对象数量或新句柄值；具体含义由操作/API 定义 |
| `Write.Data` | 输出数据起点；CONNECT 指向 `CD_CONNECTION_INFORMATION`，用户定义 API 指向 API 描述符 |
| `Write.Size` | 输出数据长度；必须与实际可读的输出数据一致 |
| `Write.Offset` | 控制台完成时使用 0；`READ_INPUT`/`WRITE_OUTPUT` 的偏移在 `CD_IO_OPERATION.Buffer.Offset` 中 |

`IO_STATUS_BLOCK` 的 `Status` 和 `Information` 都是完成语义的一部分；只检查 `Status` 而忽略 `Information` 会丢掉字节数或句柄值。

#### 17.1.3 分块读写

```c
typedef struct _CD_IO_OPERATION {
    LUID Identifier;
    CD_IO_BUFFER_DESCRIPTOR Buffer;
} CD_IO_OPERATION, *PCD_IO_OPERATION;
```

`CD_IO_OPERATION` 用于 `IOCTL_CONDRV_READ_INPUT` 和 `IOCTL_CONDRV_WRITE_OUTPUT`：

- `Identifier` 指向仍然挂起的请求；
- `Buffer.Data` 是读入目标或写出源；
- `Buffer.Size` 是本次读/写字节数；
- `Buffer.Offset` 的起点按 17.6.1 的规则确定。

#### 17.1.4 server 对象信号信息

```c
typedef struct _CD_IO_SERVER_INFORMATION {
    HANDLE InputAvailableEvent;
} CD_IO_SERVER_INFORMATION, *PCD_IO_SERVER_INFORMATION;
```

`InputAvailableEvent` 是 14 节定义的手动复位事件句柄。它只携带“可能有工作”这一级别信息，不携带请求或输入数据。

#### 17.1.5 连接信息

```c
typedef struct _CD_CONNECTION_INFORMATION {
    ULONG_PTR Process;
    ULONG_PTR Input;
    ULONG_PTR Output;
} CD_CONNECTION_INFORMATION, *PCD_CONNECTION_INFORMATION;
```

| 字段 | 控制台使用 |
|---|---|
| `Process` | 客户端进程 ID（PID）；客户端的后续请求在 `CD_IO_DESCRIPTOR.Process` 中使用同一个值 |
| `Input` | 新进程的初始输入句柄值 |
| `Output` | 新进程的初始输出句柄值 |

`CD_CONNECTION_INFORMATION` 通过 CONNECT 的完成块 `Write.Data` 返回；`IoStatus.Status = 0`，`IoStatus.Information = sizeof(CD_CONNECTION_INFORMATION)`。

#### 17.1.6 创建对象信息

```c
typedef struct _CD_CREATE_OBJECT_INFORMATION {
    ULONG ObjectType;
    ULONG ShareMode;
    ACCESS_MASK DesiredAccess;
} CD_CREATE_OBJECT_INFORMATION, *PCD_CREATE_OBJECT_INFORMATION;
```

| 字段 | 控制台使用 |
|---|---|
| `ObjectType` | 取下面四个对象类型之一 |
| `ShareMode` | 创建客户端句柄时使用的共享方式 |
| `DesiredAccess` | 新句柄的访问权限；`GENERIC` 类型用它选择当前输入/当前输出 |

对象类型：

| 值 | 名称 | 含义 |
|---|---|---|
| `0x01` | `CD_IO_OBJECT_TYPE_CURRENT_INPUT` | 当前输入对象的输入句柄 |
| `0x02` | `CD_IO_OBJECT_TYPE_CURRENT_OUTPUT` | 当前活动输出对象的输出句柄 |
| `0x03` | `CD_IO_OBJECT_TYPE_NEW_OUTPUT` | 新屏幕缓冲区对象及其输出句柄 |
| `0x04` | `CD_IO_OBJECT_TYPE_GENERIC` | 按 `DesiredAccess` 选择当前输入或当前输出 |

### 17.2 对象类型

| ABI 对象 | Windows/ConDrv 类型 | 说明 |
|---|---|---|
| server 句柄 | `\Device\ConDrv\Server` 文件/设备句柄 | server 对象的句柄，不是客户端输入/输出句柄 |
| `\Input` | ConDrv 客户端控制台句柄 | 指向输入对象；用于原始输入读取、输入记录读写、输入 API 和输入状态操作 |
| `\Output` | ConDrv 客户端控制台句柄 | 指向输出对象；用于原始输出写入、屏幕缓冲区读写、输出 API 和输出状态操作 |
| `\Reference` | ConDrv 引用句柄 | 把进程绑定到控制台；不是输入/输出通道 |
| `InputAvailableEvent` | Windows 事件句柄 | 控制台主机的唤醒信号；不是 ConDrv 句柄 |
| ConPTY signal 管道 | Windows 管道句柄 | 传递 `PTY_SIGNAL_*` 消息；不是 VT 数据管道 |
| VT input 管道 | Windows 管道/流句柄 | 终端写、控制台主机读的字节流 |
| VT output 管道 | Windows 管道/流句柄 | 控制台主机写、终端读的字节流 |
| `process` 句柄 | Windows 进程句柄 | 用于监视或终止客户端/控制台主机进程，不是控制台对象 |
| `HPCON` | opaque 伪控制台句柄 |
| `HWINSTA` | 进程窗口站（window station）句柄 |
| `USEROBJECTFLAGS` | 窗口站等用户对象的标志结构；`dwFlags` 使用 `WSF_VISIBLE` | 持有伪控制台相关句柄；不是 server 句柄 |

`HANDLE`、`PVOID`、`PVOID64` 在 ABI 中是句柄/指针的存储类型，不改变上述对象的语义。`CD_IO_DESCRIPTOR.Object` 只对输入/输出句柄和 CONNECT 线程标识有控制台语义；其他值不能被当作文档中未定义的通用对象。

### 17.3 ConDrv 操作的前条件和后条件

#### 17.3.1 `IOCTL_CONDRV_READ_IO`

**前条件**：

- server 句柄是当前控制台的 `\Device\ConDrv\Server` 句柄；
- `lpInBuffer` 为 `NULL` 时没有待提交的完成块；非 `NULL` 时指向上一次尚未提交的 `CD_IO_COMPLETE`；
- `lpOutBuffer` 指向至少能容纳一个 `CD_IO_DESCRIPTOR` 和固定请求体的缓冲区；
- 待提交完成的 `Identifier` 仍对应未完成请求。

**后条件**：

- `lpInBuffer` 描述的完成块已经提交；
- 成功时读到一个完整 `CD_IO_DESCRIPTOR`，其后的请求体按 `Function` 和 `InputSize` 解释；
- 没有消息时返回无消息/待处理结果，不能把输出缓冲区内容当作完整请求；
- 读取不生成新的完成块，除非调用方传入的完成块属于上一请求。

#### 17.3.2 `IOCTL_CONDRV_COMPLETE_IO`

**前条件**：

- `CD_IO_COMPLETE.Identifier` 对应一个已经收到但尚未完成的请求；
- 完成状态、Information 和 `Write` 描述符已经填写；
- `Write.Data` 指向的输出数据在驱动取走前保持有效。

**后条件**：

- 请求的完成被提交给客户端；
- 成功提交后该请求不再处于未完成状态；
- 提交失败时不能把已经丢失的输出数据重新当作成功完成，也不能把同一请求再次提交。

#### 17.3.3 `IOCTL_CONDRV_READ_INPUT`

**前条件**：

- 请求仍处于未完成状态；
- `Identifier` 指向该请求；
- `Buffer.Offset` 和 `Buffer.Size` 描述的区间落在该请求的输入范围内；
- `Buffer.Data` 指向可写内存。

**后条件**：

- 请求输入区间中的指定字节被读入 `Buffer.Data`；
- 不产生完成块，不改变请求在完成队列中的身份；
- 超出请求输入范围的读请求失败。

#### 17.3.4 `IOCTL_CONDRV_WRITE_OUTPUT`

**前条件**：

- 请求仍处于未完成状态；
- `Identifier` 指向该请求；
- `Buffer.Offset` 和 `Buffer.Size` 描述的区间落在该请求的输出范围内；
- `Buffer.Data` 指向可读内存。

**后条件**：

- 指定字节已经写入请求的输出数据区；
- 大输出必须在提交完成前写回；完成后才写回不保证客户端能收到；
- 不产生完成块。

#### 17.3.5 `IOCTL_CONDRV_SET_SERVER_INFORMATION`

**前条件**：

- server 句柄有效；
- `InputAvailableEvent` 是一个有效的事件句柄；
- 该 server 对象尚未登记过信号事件。

**后条件**：

- server 对象已登记该事件；
- 之后的事件置位用于要求控制台主机重新处理 ConDrv 工作；
- 重复登记同一 server 对象失败。

#### 17.3.6 `CONSOLE_IO_CONNECT`

**前条件**：

- 请求类型为 `CONSOLE_IO_CONNECT`；
- 请求输入至少包含 `CONSOLE_SERVER_MSG`；
- 当前 CONNECT 尚未被其他控制台主机接受或完成；
- 如果是后续进程，该 server 对象已经接受过 CONNECT，且首个进程建立的输入对象和初始输出对象仍有效；
- 如果是需要 handoff 的可见会话，handoff 已经成功或被明确拒绝。

**后条件**：

- 进程记录存在，后续完成块可被该进程使用；
- 进程获得初始 `\Input`/`\Output` 句柄；
- 控制台主机在首个进程连接时建立输入/输出对象；后续进程复用已有对象；
- 完成块返回 `CD_CONNECTION_INFORMATION`，或返回错误且不留下成功状态。

#### 17.3.7 `CONSOLE_IO_CREATE_OBJECT`

**前条件**：

- 请求进程仍是当前控制台的客户端；
- `CD_CREATE_OBJECT_INFORMATION` 已完整提供；
- `ObjectType`、`ShareMode` 和 `DesiredAccess` 符合对象类型语义；
- 请求的当前输入/输出对象仍有效。

**后条件**：

- 成功时创建新句柄；`CURRENT_INPUT` 指向输入对象，`CURRENT_OUTPUT` 指向当前活动输出对象，`NEW_OUTPUT` 创建独立新输出对象，`GENERIC` 按访问权限选择对象；
- 新句柄归请求进程所有；
- 失败时不留下句柄、不改变其它句柄和对象。

#### 17.3.8 `CONSOLE_IO_CLOSE_OBJECT`

这里的“关闭”只关闭 `Object` 指定的一个客户端控制台句柄：控制台主机从该进程的句柄记录中移除这个句柄 id，并使该 id 不再可被后续请求使用。它不是关闭整个控制台对象，也不是移除进程；同一输入/输出对象的其他句柄仍然有效。

**前条件**：

- `Object` 是一个当前有效的客户端控制台句柄；
- 该句柄属于请求进程或按连接规则可关闭。

**后条件**：

- 该句柄不再有效；
- 同一对象的其它句柄仍按各自生命周期保持有效；
- 依赖该句柄的等待请求按关闭/终止语义完成。

#### 17.3.9 `CONSOLE_IO_DISCONNECT`

这里的“移除客户端进程”只移除该进程在控制台中的连接记录：从进程列表删除该客户端进程 ID，删除该记录拥有的句柄和等待请求。它不终止操作系统中的客户端进程，不关闭该进程的其他 Windows 句柄，也不移除其他客户端进程或销毁仍被其他句柄引用的共享输入/输出对象。

**前条件**：

- `Process` 对应一个当前已连接的客户端进程。

**后条件**：

- 该进程从进程列表移除；
- 该进程的初始句柄和由它创建的额外句柄不再有效；
- 该进程的等待请求被清理；
- 其它进程和共享输入/输出对象不受影响；最后一个进程断开时按 15.1 处理共享对象。

#### 17.3.10 `CONSOLE_IO_RAW_WRITE` 和 `CONSOLE_IO_RAW_READ`

`CONSOLE_IO_RAW_WRITE` 复用 `WriteConsoleA` 的处理路径，`CONSOLE_IO_RAW_READ` 复用 `ReadConsoleA` 的处理路径。它们不是新的控制台 API 语义，不使用 `CONSOLE_MSG_HEADER` 或 API 描述符。

**`CONSOLE_IO_RAW_WRITE`**：

- `Object` 是输出对象句柄；
- 请求输入区是待写入的字节；
- 不使用输出数据区；
- 按 `WriteConsoleA` 处理，使用控制台输出代码页解释字节；
- 可写入的字节数受请求输入区大小限制，`IoStatus.Information` 返回实际写入字节数；
- 输出对象、写入游标或屏幕状态按 `WriteConsoleA` 的语义更新；处理可能同步完成，也可能按 `WriteConsoleA` 的等待机制挂起。

**`CONSOLE_IO_RAW_READ`**：

- `Object` 是输入对象句柄；
- 请求输出区是接收字节的缓冲区；
- 不使用输入数据区；
- 按 `ReadConsoleA` 处理，使用控制台输入代码页转换字符；`ProcessControlZ` 置位；
- `IoStatus.Information` 返回实际读取的字节数；
- 输入不足时按 `ReadConsoleA` 的等待机制挂起，由后续输入或关闭语义完成。

两种原始操作都只使用顶层 `CD_IO_DESCRIPTOR` 的 `Object`、`Process`、`InputSize`/`OutputSize` 和请求数据区；它们不要求控制台 API 消息头。

#### 17.3.11 `CONSOLE_IO_RAW_FLUSH`

`CONSOLE_IO_RAW_FLUSH` 刷新输入缓冲区，不是输出缓冲区，也不是刷新屏幕或 VT 输出。

**前条件**：

- 请求类型为 `CONSOLE_IO_RAW_FLUSH`；
- `Object` 是当前客户端进程的有效输入对象句柄；
- `Process` 是当前客户端进程 ID；
- 请求不使用额外输入/输出数据区，处理只依赖请求描述符；
- 控制台输入对象有效。

**处理方式**：

1. 校验 `Object` 对应的客户端控制台句柄，取得其输入对象；
2. 清空该输入对象的输入记录队列；
3. 复位输入队列的输入可用状态；
4. 不修改输入模式、其他输入对象、输出对象、屏幕缓冲区或待处理读请求；
5. 同步完成请求；句柄无效或输入对象不可用时返回错误，不执行清理。

**后条件**：

- 输入队列为空；
- 输入可用事件在队列为空时处于复位状态；
- 不产生输出数据区，不进入 pending；
- 等待中的输入读取请求不因本操作被完成或终止。

#### 17.3.12 `CONSOLE_IO_USER_DEFINED`

**前条件**：

- `InputSize` 至少包含 `CONSOLE_MSG_HEADER`；
- API 号和 API 描述符通过 6.1/6.3 的校验；
- 请求进程是当前控制台的客户端。

**后条件**：

- 同步 API：完成块以及实际输出已经填写；
- pending API：请求保存到该 API 对应的等待状态，直到输入或控制事件满足；
- 错误 API：返回错误状态，不留下未完成的 API 请求。

### 17.4 Handoff、控制事件和管道协议类型

#### 17.4.1 `CONSOLE_PORTABLE_ATTACH_MSG`

```c
typedef struct _CONSOLE_PORTABLE_ATTACH_MSG {
    DWORD IdLowPart;
    LONG IdHighPart;
    ULONG64 Process;
    ULONG64 Object;
    ULONG Function;
    ULONG InputSize;
    ULONG OutputSize;
} CONSOLE_PORTABLE_ATTACH_MSG;
```

| 字段 | 使用 |
|---|---|
| `IdLowPart` / `IdHighPart` | 未完成 CONNECT 的 LUID |
| `Process` | 发起 CONNECT 的客户端进程 id |
| `Object` | 发起 CONNECT 的线程 id |
| `Function` | `CONSOLE_IO_CONNECT` |
| `InputSize` / `OutputSize` | CONNECT 描述符的大小字段 |

该结构不包含 CONSOLE_SERVER_MSG 主体；接管方使用 LUID 和 server 句柄通过 `IOCTL_CONDRV_READ_INPUT` 读取主体。

#### 17.4.2 `TERMINAL_STARTUP_INFO`

```c
typedef struct _TERMINAL_STARTUP_INFO {
    BSTR pszTitle;
    BSTR pszIconPath;
    LONG iconIndex;
    DWORD dwX;
    DWORD dwY;
    DWORD dwXSize;
    DWORD dwYSize;
    DWORD dwXCountChars;
    DWORD dwYCountChars;
    DWORD dwFillAttribute;
    DWORD dwFlags;
    WORD wShowWindow;
} TERMINAL_STARTUP_INFO;
```

控制台传给终端的主要字段是 `pszTitle`、`dwXCountChars`、`dwYCountChars`、`dwFlags` 和 `wShowWindow`。`pszIconPath`、`iconIndex`、位置、像素尺寸、`dwFillAttribute` 等字段保持零值。`BSTR` 在调用期间有效；终端必须复制需要保留的字符串。

#### 17.4.3 `CONSOLECONTROL` 和 `CONSOLEENDTASK`

```c
typedef enum _CONSOLECONTROL {
    Reserved1,
    ConsoleNotifyConsoleApplication,
    Reserved2,
    ConsoleSetCaretInfo,
    Reserved3,
    ConsoleSetForeground,
    ConsoleSetWindowOwner,
    ConsoleEndTask,
} CONSOLECONTROL;

typedef struct _CONSOLEENDTASK {
    HANDLE ProcessId;
    HWND hwnd;
    ULONG ConsoleEventCode;
    ULONG ConsoleFlags;
} CONSOLEENDTASK, *PCONSOLEENDTASK;
```

`ConsoleEndTask` 用于把 Ctrl+C/Ctrl+Break/Ctrl+Close 事件交付到单个目标进程：

- `ProcessId` 是目标进程 ID，按 `HANDLE` 存储；
- `hwnd` 是控制台窗口，headless 模式为空；
- `ConsoleEventCode` 取 `CTRL_C_EVENT`、`CTRL_BREAK_EVENT` 或 `CTRL_CLOSE_EVENT`；
- `ConsoleFlags` 分别为 `0x1`、`0x2`、`0x4`。

`ConsoleControl` 的实际签名：


#### 17.4.4 控制事件管道结构

```c
typedef struct _CONSOLEENDTASKDATA {
    DWORD dwSize;
    DWORD ProcessId;
    ULONG ConsoleEventCode;
    ULONG ConsoleFlags;
} CONSOLEENDTASKDATA, *PCONSOLEENDTASKDATA;
```

handoff signal 管道上的 `ConsoleEndTask` 消息是：

```text
1 字节 code（ConsoleEndTask）
后接 CONSOLEENDTASKDATA
```

`CONSOLEENDTASKDATA.dwSize` 是该结构体大小，接收方按它确定主体长度；`ProcessId` 是目标进程 id，其余字段按 17.4.3 规则解释。

其它 handoff 控制消息使用的结构：

```c
typedef struct _CONSOLE_PROCESS_INFO {
    IN DWORD dwProcessID;
    IN DWORD dwFlags;
} CONSOLE_PROCESS_INFO, *PCONSOLE_PROCESS_INFO;

typedef struct _CONSOLENOTIFYAPPDATA {
    IN DWORD dwSize;
    IN DWORD dwProcessID;
} CONSOLENOTIFYAPPDATA, *PCONSOLENOTIFYAPPDATA;

typedef struct _CONSOLESETFOREGROUNDDATA {
    DWORD dwSize;
    DWORD ProcessId;
    bool Foreground;
} CONSOLESETFOREGROUNDDATA, *PCONSOLESETFOREGROUNDDATA;
```

`CPI_NEWPROCESSWINDOW` 用于 `ConsoleNotifyConsoleApplication` 的 `dwFlags` 参数值。

#### 17.4.5 ConPTY signal 值

| 值 | 名称 | payload |
|---|---|---|
| 1 | `PTY_SIGNAL_SHOWHIDE_WINDOW` | 16 位显示/隐藏标志 |
| 2 | `PTY_SIGNAL_CLEAR_WINDOW` | 16 位 `keepCursorRow` 标志 |
| 3 | `PTY_SIGNAL_REPARENT_WINDOW` | 64 位 owner `HWND` |
| 8 | `PTY_SIGNAL_RESIZE_WINDOW` | 32 位打包尺寸：低 16 位列，高 16 位行 |

这些信号没有结构体长度字段；消息由 2 字节 Id 和按 Id 决定的固定 payload 构成。`PTY_SIGNAL_CLEAR_WINDOW` 的 payload 语义见第 9 节。

#### 17.4.6 API 类型和对象的完成关系

- ConDrv 顶层请求/完成使用 `CD_IO_DESCRIPTOR`、`CD_IO_COMPLETE` 和 `CD_IO_OPERATION`；
- 控制台 API 使用 `CONSOLE_MSG_HEADER` 和 0018 中的 Layer 1/2/3 消息结构；
- handoff 使用 `CONSOLE_PORTABLE_ATTACH_MSG`、`TERMINAL_STARTUP_INFO` 和 COM 方法参数；
- 控制事件使用 `CONSOLE_CTRLEVENT_MSG`、`CONSOLEENDTASK` 和 `CONSOLEENDTASKDATA`；
- 控制台对象使用 `\Input`/`\Output`/`\Reference` 句柄，控制台主机信号使用 `InputAvailableEvent`，ConPTY 使用 signal 管道及 VT 输入/输出管道。

这些类型的创建、使用和释放条件分别见第 2 至 16 节；类型字段定义是本节的 ABI 约束，不能用实现内部结构替代。

### 17.5 使用的 Windows 基础类型

以下类型来自 Windows SDK；控制台 ABI 只使用其公开定义，不改变布局或语义：

| 类型 | 控制台用途 |
|---|---|
| `LUID` | `CD_IO_DESCRIPTOR.Identifier`、`CD_IO_COMPLETE.Identifier`、`CD_IO_OPERATION.Identifier` |
| `IO_STATUS_BLOCK` | `CD_IO_COMPLETE.IoStatus`；使用 `Status` 和 `Information` |
| `ACCESS_MASK` | `CD_CREATE_OBJECT_INFORMATION.DesiredAccess` |
| `HANDLE` | 各类内核/事件/进程/管道句柄 |
| `HWND` | 控制台窗口、伪窗口和 owner 窗口 |
| `BSTR` | `TERMINAL_STARTUP_INFO` 的字符串字段 |
| `COORD` | 字符坐标、缓冲区/窗口尺寸、光标位置 |
| `STARTUPINFOEXW` | 带属性列表的进程启动信息 |
| `PROCESS_INFORMATION` | `CreateProcessW` 的进程/线程句柄和 id 输出 |
| `PROC_THREAD_ATTRIBUTE_LIST` | `UpdateProcThreadAttribute` 的属性列表 |
| `HPCON` | opaque 伪控制台句柄 |
| `HWINSTA` | 进程窗口站（window station）句柄 |
| `USEROBJECTFLAGS` | 窗口站等用户对象的标志结构；`dwFlags` 使用 `WSF_VISIBLE` |

上述 SDK 类型中的坐标和标志位按 Windows SDK 定义解释；本文件没有定义替代布局。控制台 ABI 新增的字段和结构体使用 `common/os/Console` 和 handoff 头文件中的定义。

### 17.6 ABI 函数原型与参数

以下函数原型和参数值集中列出本文件实际调用的 Windows/NT/COM 函数。各章节只描述重点参数、行为和前置/后置条件，完整参数值以本节为准。

#### 17.6.1 ConDrv 句柄和 I/O

```c
NTSTATUS NtCreateFile(
    PHANDLE FileHandle,
    ACCESS_MASK DesiredAccess,
    POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize,
    ULONG FileAttributes,
    ULONG ShareAccess,
    ULONG CreateDisposition,
    ULONG CreateOptions,
    PVOID EaBuffer,
    ULONG EaLength);

BOOL DeviceIoControl(
    HANDLE hDevice,
    DWORD dwIoControlCode,
    LPVOID lpInBuffer,
    DWORD nInBufferSize,
    LPVOID lpOutBuffer,
    DWORD nOutBufferSize,
    LPDWORD lpBytesReturned,
    LPOVERLAPPED lpOverlapped);

BOOL DuplicateHandle(
    HANDLE hSourceProcessHandle,
    HANDLE hSourceHandle,
    HANDLE hTargetProcessHandle,
    LPHANDLE lpTargetHandle,
    DWORD dwDesiredAccess,
    BOOL bInheritHandle,
    DWORD dwOptions);
```

**`NtCreateFile` 参数值**

控制台主机创建 `\Device\ConDrv\Server` 时使用以下参数：

| 参数 | 值 |
|---|---|
| `FileHandle` | 接收 server 句柄的地址 |
| `DesiredAccess` | `GENERIC_READ \| GENERIC_WRITE \| SYNCHRONIZE` |
| `ObjectAttributes` | `InitializeObjectAttributes` 初始化；名称 `\Device\ConDrv\Server`；根目录为空；`OBJ_CASE_INSENSITIVE`；需要继承时增加 `OBJ_INHERIT` |
| `IoStatusBlock` | 可写的 `IO_STATUS_BLOCK` |
| `AllocationSize` | `NULL` |
| `FileAttributes` | `FILE_ATTRIBUTE_NORMAL` |
| `ShareAccess` | `FILE_SHARE_READ \| FILE_SHARE_WRITE \| FILE_SHARE_DELETE` |
| `CreateDisposition` | `FILE_OPEN` |
| `CreateOptions` | `0` |
| `EaBuffer` | `NULL` |
| `EaLength` | `0` |

相对已有 server 句柄打开 `\Reference`、`\Input`、`\Output` 时：

- `ObjectAttributes.RootDirectory` 是该 server 句柄；
- `ObjectAttributes.ObjectName` 分别为 `\Reference`、`\Input`、`\Output`；
- `DesiredAccess` 为 `GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE`；
- `ShareAccess` 为 `FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE`；
- `CreateDisposition = FILE_OPEN`，`CreateOptions = 0`；
- `EaBuffer = NULL`，`EaLength = 0`；
- 需要把句柄直接继承给子进程时设置 `OBJ_INHERIT`；通过 `PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE` 传递的 `\Reference` 不要求子进程继承该句柄值。

**`DeviceIoControl` 参数值**

控制台主机使用的 IOCTL 参数如下。所有调用中的 `lpOverlapped` 为 `NULL`，`lpBytesReturned` 指向可写的 `DWORD`。

| IOCTL | `lpInBuffer` / `nInBufferSize` | `lpOutBuffer` / `nOutBufferSize` |
|---|---|---|
| `IOCTL_CONDRV_SET_SERVER_INFORMATION` | `CD_IO_SERVER_INFORMATION *` / `sizeof(CD_IO_SERVER_INFORMATION)` | `NULL` / `0` |
| `IOCTL_CONDRV_READ_IO` | 上一请求的 `CD_IO_COMPLETE *` / `sizeof(CD_IO_COMPLETE)`；没有上一请求时为 `NULL` / `0` | 指向接收请求头部的 `CD_IO_DESCRIPTOR *`；大小为 `sizeof(CD_IO_DESCRIPTOR) + 4096`（固定请求体为 4096 字节） |
| `IOCTL_CONDRV_COMPLETE_IO` | `CD_IO_COMPLETE *` / `sizeof(CD_IO_COMPLETE)` | `NULL` / `0` |
| `IOCTL_CONDRV_READ_INPUT` | `CD_IO_OPERATION *` / `sizeof(CD_IO_OPERATION)` | `NULL` / `0` |
| `IOCTL_CONDRV_WRITE_OUTPUT` | `CD_IO_OPERATION *` / `sizeof(CD_IO_OPERATION)` | `NULL` / `0` |

`CD_IO_OPERATION`：

| 字段 | 含义 |
|---|---|
| `Identifier` | 目标请求的 `CD_IO_DESCRIPTOR.Identifier` |
| `Buffer.Data` | 读入目标或写出源地址 |
| `Buffer.Size` | 本次传输字节数 |
| `Buffer.Offset` | 输入时：从请求体起点（`CONSOLE_MSG_HEADER` 起点）计算的字节偏移；输出时：从 API 描述符起点（`ApiMsg` 起点，不含 `CONSOLE_MSG_HEADER`）计算的字节偏移 |

`IOCTL_CONDRV_READ_IO` 的接收缓冲区从 `CD_IO_DESCRIPTOR` 开始，不包含 `CD_IO_COMPLETE`；`ReadIo` 成功的条件是返回至少一个完整请求头。`CD_IO_DESCRIPTOR` 之后的固定请求体由后续字段和 `InputSize`/`OutputSize` 描述。

**`DuplicateHandle` 参数值**

控制台启动路径用它为标准错误复制输出句柄：

- `hSourceProcessHandle` = 当前进程；
- `hSourceHandle` = `\Output` 句柄；
- `hTargetProcessHandle` = 当前进程；
- `lpTargetHandle` = 标准错误句柄的输出位置；
- `dwDesiredAccess` = `0`；
- `bInheritHandle` = `TRUE`；
- `dwOptions` = `DUPLICATE_SAME_ACCESS`。

`CreatePseudoConsole` 的调用方也可以使用 `DuplicateHandle` 复制输入/输出管道句柄，使句柄满足继承要求；复制后的句柄仍指向同一管道对象。

#### 17.6.2 客户端进程启动

```c
BOOL CreateProcessW(
    LPCWSTR lpApplicationName,
    LPWSTR lpCommandLine,
    LPSECURITY_ATTRIBUTES lpProcessAttributes,
    LPSECURITY_ATTRIBUTES lpThreadAttributes,
    BOOL bInheritHandles,
    DWORD dwCreationFlags,
    LPVOID lpEnvironment,
    LPCWSTR lpCurrentDirectory,
    LPSTARTUPINFOW lpStartupInfo,
    LPPROCESS_INFORMATION lpProcessInformation);

BOOL UpdateProcThreadAttribute(
    LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList,
    DWORD dwFlags,
    DWORD_PTR Attribute,
    PVOID lpValue,
    SIZE_T cbSize,
    PVOID lpPreviousValue,
    PSIZE_T lpReturnSize);

BOOL InitializeProcThreadAttributeList(
    LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList,
    DWORD dwAttributeCount,
    DWORD dwFlags,
    PSIZE_T lpSize);

VOID DeleteProcThreadAttributeList(
    LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList);
```

**`CreateProcessW` 参数值**


用于直接启动控制台程序时：

| 参数 | 值 |
|---|---|
| `lpApplicationName` | `NULL`，由 `lpCommandLine` 解析 |
| `lpCommandLine` | 可写的完整客户端命令行 |
| `lpProcessAttributes` / `lpThreadAttributes` | `NULL` |
| `bInheritHandles` | `TRUE` |
| `dwCreationFlags` | 包含 `EXTENDED_STARTUPINFO_PRESENT` |
| `lpEnvironment` | `NULL` |
| `lpCurrentDirectory` | 客户端启动目录 |
| `lpStartupInfo` | `&startupInfoEx.StartupInfo` |
| `lpProcessInformation` | 接收客户端进程和线程句柄的结构 |

用于伪控制台客户端时：`bInheritHandles = FALSE`，`dwCreationFlags` 包含 `EXTENDED_STARTUPINFO_PRESENT`，并设置 `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE`；其余参数按上表使用。

**`UpdateProcThreadAttribute` 参数值**

客户端进程启动中设置的属性：

| Attribute | `lpValue` | `cbSize` |
|---|---|---|
| `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` | `{ \Input, \Output, 标准错误复制句柄 }` | `3 * sizeof(HANDLE)` |
| `PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE` | `&\Reference` 句柄值 | `sizeof(HANDLE)` |
| `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` | `hPC`（HPCON 值本身，不是 `&hPC`） | `sizeof(HPCON)` |

属性列表在调用 `CreateProcessW` 前通过 `InitializeProcThreadAttributeList` 初始化，并在最后调用 `DeleteProcThreadAttributeList`。`UpdateProcThreadAttribute` 的 `lpAttributeList` 指向该属性列表，`dwFlags` 为 0，`lpPreviousValue` 和 `lpReturnSize` 为 `NULL`；`InitializeProcThreadAttributeList` 的 `lpAttributeList` 指向列表，`dwAttributeCount` 是设置的属性数量，`dwFlags` 为 0，`lpSize` 是列表所需/已分配大小；`DeleteProcThreadAttributeList` 的 `lpAttributeList` 指向同一列表。

`PROC_THREAD_ATTRIBUTE_CONSOLE_REFERENCE` 的作用是把子进程绑定到这个控制台的 reference 对象；传递方式见 4.1.1。它不能替代标准输入/输出句柄。子进程不继承 server 句柄。

#### 17.6.3 管道、伪控制台和数据读写

```c
BOOL CreatePipe(
    PHANDLE hReadPipe,
    PHANDLE hWritePipe,
    LPSECURITY_ATTRIBUTES lpPipeAttributes,
    DWORD nSize);

HRESULT WINAPI CreatePseudoConsole(
    COORD size,
    HANDLE hInput,
    HANDLE hOutput,
    DWORD dwFlags,
    HPCON* phPC);

HRESULT WINAPI ConptyCreatePseudoConsole(
    COORD size,
    HANDLE hInput,
    HANDLE hOutput,
    DWORD dwFlags,
    HPCON* phPC);

BOOL ReadFile(
    HANDLE hFile,
    LPVOID lpBuffer,
    DWORD nNumberOfBytesToRead,
    LPDWORD lpNumberOfBytesRead,
    LPOVERLAPPED lpOverlapped);

BOOL WriteFile(
    HANDLE hFile,
    LPCVOID lpBuffer,
    DWORD nNumberOfBytesToWrite,
    LPDWORD lpNumberOfBytesWritten,
    LPOVERLAPPED lpOverlapped);
```

**`CreatePipe` 参数值**

- `hReadPipe`、`hWritePipe` 是调用产生的读端和写端；
- `lpPipeAttributes` 指向 `SECURITY_ATTRIBUTES`；需要控制台主机继承对应端点时，`bInheritHandle` 为 `TRUE`；
- `nSize` 是管道缓冲区大小，控制台使用 0，由系统选择大小。

**`CreatePseudoConsole` / `ConptyCreatePseudoConsole` 参数值**

- `size` 是伪控制台的初始字符尺寸；
- `hInput` 是输入管道的读端，由控制台主机继承并使用；终端保留写端；
- `hOutput` 是输出管道的写端，由控制台主机继承并使用；终端保留读端；
- `dwFlags` 是 `PSEUDOCONSOLE_*` 标志；
- `phPC` 输出 `HPCON`。`HPCON` 持有 pseudo console 相关句柄，但不拥有调用方传入的 `hInput`/`hOutput`；
- `ConptyCreatePseudoConsole` 与 `CreatePseudoConsole` 使用相同参数布局。

**`ReadFile` / `WriteFile` 参数值**

| 参数 | 使用 |
|---|---|
| `hFile` | 输入/输出管道句柄 |
| `lpBuffer` | 读写缓冲区 |
| `nNumberOfBytesToRead` / `nNumberOfBytesToWrite` | 本次请求的字节数 |
| `lpNumberOfBytesRead` / `lpNumberOfBytesWritten` | 实际字节数输出 |
| `lpOverlapped` | 同步读取/写入时为 `NULL`；VT 管道不要求调用方使用重叠 IO |

#### 17.6.4 事件

```c
HANDLE CreateEventW(
    LPSECURITY_ATTRIBUTES lpEventAttributes,
    BOOL bManualReset,
    BOOL bInitialState,
    LPCWSTR lpName);

BOOL SetEvent(HANDLE hEvent);
BOOL ResetEvent(HANDLE hEvent);
```

**`CreateEventW` / `SetEvent` / `ResetEvent` 参数值**

- `CreateEventW`：`lpEventAttributes = NULL`，`bManualReset = TRUE`，`bInitialState = FALSE`，`lpName = NULL`；
- `SetEvent` / `ResetEvent`：`hEvent` 是 14.1 创建、14.2 登记的事件句柄。

#### 17.6.5 控制事件

```c
NTSTATUS ConsoleControl(
    CONSOLECONTROL Command,
    PVOID ConsoleInformation,
    DWORD ConsoleInformationLength);
```

`ConsoleControl` 没有导入库符号，必须通过 `GetProcAddress` 获取函数指针，不能静态链接；解析方式见 17.6.8。

**`ConsoleControl` 参数值**

- `Command = ConsoleEndTask`；
- `ConsoleInformation = &CONSOLEENDTASK`；
- `ConsoleInformationLength = sizeof(CONSOLEENDTASK)`。

**`CONSOLEENDTASK` 字段值**

对每个目标进程，控制台主机必须填写：

| 字段 | 值 |
|---|---|
| `ProcessId` | 目标进程 ID；按 `HANDLE` 类型传入 |
| `hwnd` | 窗口模式的控制台窗口；无窗口模式为空 |
| `ConsoleEventCode` | `CtrlEvent`（`CTRL_C_EVENT` 或 `CTRL_BREAK_EVENT`） |
| `ConsoleFlags` | Ctrl+C 为 `0x1`，Ctrl+Break 为 `0x2`，Ctrl+Close 为 `0x4` |

#### 17.6.6 Handoff 方法

```c
HRESULT IConsoleHandoff::EstablishHandoff(
    [in, system_handle(sh_file)] HANDLE server,
    [in, system_handle(sh_event)] HANDLE inputEvent,
    [in, ref] PCCONSOLE_PORTABLE_ATTACH_MSG msg,
    [in, system_handle(sh_pipe)] HANDLE signalPipe,
    [in, system_handle(sh_process)] HANDLE inboxProcess,
    [out, system_handle(sh_process)] HANDLE* process);

HRESULT ITerminalHandoff3::EstablishPtyHandoff(
    [out, system_handle(sh_pipe)] HANDLE* in,
    [out, system_handle(sh_pipe)] HANDLE* out,
    [in, system_handle(sh_pipe)] HANDLE signal,
    [in, system_handle(sh_file)] HANDLE reference,
    [in, system_handle(sh_process)] HANDLE server,
    [in, system_handle(sh_process)] HANDLE client,
    [in] const TERMINAL_STARTUP_INFO* startupInfo);
```

**`IConsoleHandoff::EstablishHandoff` 参数值**

| 参数 | 使用 |
|---|---|
| `server` | 待接管 CONNECT 的 server 句柄；接管方复制自己需要的句柄 |
| `inputEvent` | 控制台主机的 InputAvailableEvent；接管方需要时复制 |
| `msg` | CONNECT 描述符的 portable attach 信息；只在调用期间有效，接管方用它读取 CONNECT 主体 |
| `signalPipe` | handoff 控制事件信号管道；接管方需要时复制 |
| `inboxProcess` | 发起方进程句柄；接管方用于观察发起方 |
| `process` | 输出接管方进程句柄；由发起方持有并关闭 |

**`ITerminalHandoff3::EstablishPtyHandoff` 参数值**

这里的 `server`/`client` 是进程句柄，不是 server 对象句柄：

- `server` 是当前控制台主机进程的句柄；
- `client` 是控制台客户端进程的句柄；
- `signal` 是终端写信号、控制台主机读信号的管道写端；
- `reference` 是绑定该客户端的 ConDrv `\Reference` 句柄；
- `in`/`out` 是终端返回的两条管道句柄。

**`TERMINAL_STARTUP_INFO` 字段值**

| 字段 | 来源 |
|---|---|
| `pszTitle` | CONNECT 的标题字符串 |
| `dwXCountChars` / `dwYCountChars` | CONNECT 的窗口字符尺寸；缺失时使用屏幕缓冲区尺寸或默认尺寸 |
| `dwFlags` | 至少包含 `STARTF_USECOUNTCHARS` |
| `wShowWindow` | `STARTF_USESHOWWINDOW` 置位时使用 CONNECT 的 `ShowWindow`，否则使用 `SW_SHOWNORMAL` |

其余未由 CONNECT 提供的字段在当前控制台用法中保持零值。`startupInfo` 是本次调用的入参；终端必须在返回前复制自己需要保留的 `BSTR` 和字段，不能保存该指针。

**读取 CONNECT 主体的 `DeviceIoControl` 参数值**

| 参数 | 值 |
|---|---|
| `Identifier` | `{ msg->IdLowPart, msg->IdHighPart }` |
| `Buffer.Data` | 接收 `CONSOLE_SERVER_MSG` 的缓冲区 |
| `Buffer.Size` | `sizeof(CONSOLE_SERVER_MSG)` |
| `Buffer.Offset` | 0 |

#### 17.6.7 会话和窗口站可见性查询

```c
DWORD GetCurrentProcessId(void);

BOOL ProcessIdToSessionId(
    DWORD dwProcessId,
    DWORD* pSessionId);

HWINSTA GetProcessWindowStation(void);

BOOL GetUserObjectInformationW(
    HANDLE hObj,
    int nIndex,
    PVOID pvInfo,
    DWORD nLength,
    LPDWORD lpnLengthNeeded);
```

控制台主机按以下步骤判断当前会话是否允许显示 GUI：

1. 调用 `GetCurrentProcessId` 取得当前进程 ID；无参数；
2. 调用 `ProcessIdToSessionId`，`dwProcessId` 为该进程 ID，`pSessionId` 指向可写的 `DWORD`；调用失败或返回的会话 ID 为 0 时，不能保证 GUI 可见；
3. 调用 `GetProcessWindowStation`，无参数，返回当前进程的 `HWINSTA`；返回空句柄时，不能保证 GUI 可见；
4. 调用 `GetUserObjectInformationW`，`hObj` 为该窗口站句柄，`nIndex = UOI_FLAGS`，`pvInfo = &USEROBJECTFLAGS`，`nLength = sizeof(USEROBJECTFLAGS)`，`lpnLengthNeeded = NULL`；调用失败或 `USEROBJECTFLAGS.dwFlags` 不含 `WSF_VISIBLE` 时，不能保证 GUI 可见。

只有上述查询都成功、会话 ID 非 0 且窗口站带 `WSF_VISIBLE` 时，当前会话才视为允许显示 GUI。

#### 17.6.8 动态解析 `user32!ConsoleControl`

`ConsoleControl` 没有可静态链接的导入库，必须使用用户态函数指针动态调用：

```c
typedef NTSTATUS (WINAPI *PFN_ConsoleControl)(
    CONSOLECONTROL Command,
    PVOID ConsoleInformation,
    DWORD ConsoleInformationLength);

BOOL GetModuleHandleExW(
    DWORD dwFlags,
    LPCWSTR lpModuleName,
    HMODULE* phModule);

HMODULE LoadLibraryExW(
    LPCWSTR lpLibFileName,
    HANDLE hFile,
    DWORD dwFlags);

FARPROC GetProcAddress(
    HMODULE hModule,
    LPCSTR lpProcName);
```

控制台主机在初始化时解析一次，并缓存结果：

1. 调用 `GetModuleHandleExW`，`dwFlags = GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT`，`lpModuleName = L"user32.dll"`，`phModule` 指向接收模块句柄的 `HMODULE`；
2. 如果 `user32.dll` 尚未加载，调用 `LoadLibraryExW`，`lpLibFileName = L"user32.dll"`，`hFile = NULL`，`dwFlags = LOAD_LIBRARY_SEARCH_SYSTEM32`；
3. 调用 `GetProcAddress`，`hModule` 为取得模块句柄，`lpProcName = "ConsoleControl"`；把返回值转换为 `PFN_ConsoleControl`；
4. 缓存该函数指针，后续控制事件交付直接通过它调用 `ConsoleControl(ConsoleEndTask, ...)`；解析失败时不能调用空函数指针。

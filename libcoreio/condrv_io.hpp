// ── libcoreio/condrv_io.hpp ───────────────────────────────
// ConDrv 驱动通信 — IOCTL 原语
//
// ConDrv (condrv.sys) 是 Windows 内核控制台驱动。
// 用户态组件通过 IOCTL 与其交互。
//
// 三个 IOCTL 的含义：
//   IOCTL_READ_IO (1, METHOD_OUT_DIRECT)
//     — 读取下一条消息。lpInBuffer 传入上一轮的 CD_IO_COMPLETE
//       （首次为 null）。lpOutBuffer 接收 CD_IO_DESCRIPTOR + body。
//     没有消息时阻塞；被 CancelIoEx 取消时返回 ERROR_OPERATION_ABORTED，
//     调用方应先对 server 做一次非阻塞等待后再试。
//     ERROR_PIPE_NOT_CONNECTED / BROKEN_PIPE / NO_DATA
//     表示客户端全部断开，应退出循环。
//   IOCTL_COMPLETE_IO (2, METHOD_NEITHER)
//     — 提交完成结果。CONNECT 消息的完成包含 CD_CONNECTION_INFO。
//   IOCTL_SET_SERVER (7, METHOD_NEITHER)
//     — 注册 InputAvailableEvent。驱动在消息就绪时 SetEvent，
//       使 server 的非阻塞等待可唤醒。
//
// 异步完成模型：默认不立即 complete_io——填充 msg.complete，在下一轮
//   read_io 作为 lpInBuffer 提交，比每次调用 complete_io 少一次 IOCTL 往返。
//   CONNECT 也走同一模型；只有无法 piggyback 的调用方（循环马上退出、或
//   io_msg 是临时对象）才显式 complete_io。

#pragma once
#include <windows.h>
#include <winioctl.h>
#include <winternl.h>
#include "utility/log.hpp"
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>
#include "win32/handle.hpp"
#include "win32/error.hpp"
#include "win32/io.hpp"
#include "win32/string.hpp"
#include "os/Console/condrv.h"
#include "os/Console/conmsgl1.h"
#include "ntapi/condrv.hpp"
#include "utility/log.hpp"

namespace corehost::coreio
{

namespace error
{
inline constexpr LONG status_invalid_parameter = 0xC000000D;
inline constexpr LONG status_invalid_handle = 0xC0000008;
inline constexpr LONG status_buffer_too_small = 0xC0000023;
inline constexpr LONG status_illegal_function = 0xC00000AF;
inline constexpr LONG status_not_implemented = 0xC0000002;
inline constexpr LONG status_not_supported = 0xC00000BB;
// Ctrl+C / Ctrl+Break 结束挂起读时返回的状态；
// 读路径共用这一状态。
inline constexpr LONG status_alerted = 0x00000101;
inline constexpr LONG status_thread_terminating = 0xC000004B;

} // namespace error

using namespace error;

inline constexpr DWORD IOCTL_READ_IO = CTL_CODE(FILE_DEVICE_CONSOLE, 1, METHOD_OUT_DIRECT, FILE_ANY_ACCESS);
inline constexpr DWORD IOCTL_COMPLETE_IO = CTL_CODE(FILE_DEVICE_CONSOLE, 2, METHOD_NEITHER, FILE_ANY_ACCESS);
inline constexpr DWORD IOCTL_READ_INPUT = CTL_CODE(FILE_DEVICE_CONSOLE, 3, METHOD_NEITHER, FILE_ANY_ACCESS);
inline constexpr DWORD IOCTL_WRITE_OUTPUT = CTL_CODE(FILE_DEVICE_CONSOLE, 4, METHOD_NEITHER, FILE_ANY_ACCESS);
inline constexpr DWORD IOCTL_SET_SERVER = CTL_CODE(FILE_DEVICE_CONSOLE, 7, METHOD_NEITHER, FILE_ANY_ACCESS);

enum class read_io_result : uint8_t
{
    got_message,
    no_message,
    disconnected,
};

enum class request_state : uint8_t
{
    completed,
    pending,
};

// ── 消息缓冲区 ──────────────────────────────────────────────
// 包含完成块 + 描述符 + 消息体（最大 4KB）。
//
// 消息在 ConDrv 驱动和用户态之间的流动：
//   1. read_io(server, nullptr, msg)      — 读取首条消息
//   2. Handler 填充 msg.complete            — 准备完成信息
//   3. read_io(server, &msg.complete, msg)  — 下一轮循环中提交上轮完成 + 读取新消息
//   4. 重复步骤 2-3 直到断开
//
// 这种设计避免了多余的 complete_io IOCTL：完成信息在下一轮
// read_io 的 lpInBuffer 中提交，而不是单独调用 DeviceIoControl。
struct io_msg
{
    CD_IO_COMPLETE complete;
    CD_IO_DESCRIPTOR descriptor;
    BYTE body[4096];

    // Request-owned payload that no longer fits in body. It is outside the
    // ConDrv ABI packet: READ_IO/complete_io still use the fixed fields above.
    // Output is written to the client with IOCTL_CONDRV_WRITE_OUTPUT before
    // completion; input is fetched with IOCTL_CONDRV_READ_INPUT on demand.
    // They are separate because a request (for example ReadConsole with large
    // initial input plus a large output buffer) can own both directions at
    // once; one vector cannot preserve both while the request is pending.
    std::vector<BYTE> output_payload;
    ULONG output_offset{};
    bool output_external{};

    // Variable input beyond the fixed body. The first read() that sees a tail
    // fills this request-owned buffer with ReadInput; pending requests keep it
    // with their message copy instead of sharing a reader-local scratch buffer.
    std::vector<BYTE> input_payload;
    ULONG input_payload_offset{};
};

// ── set_server_info ────────────────────────────────────────
// 对应原版 ConsoleCreateIoThread 中 else 分支:
//   CD_IO_SERVER_INFORMATION ServerInformation;
//   ServerInformation.InputAvailableEvent = g.hInputEvent.get();
//   g.pDeviceComm->SetServerInformation(&ServerInformation);
// 同一个服务器只接受一次登记；重复登记在驱动侧会失败。
//
// 失败即抛 win32::error：登记不上 InputAvailableEvent，驱动就不会在消息就绪时
// SetEvent，server 的非阻塞等待永远唤不醒——后面没法正常工作，所以这里不能吞掉。
inline void set_server_info(win32::handle_view server, win32::handle_view event)
{
    CD_IO_SERVER_INFORMATION info{};
    info.InputAvailableEvent = event.get();
    DWORD r = 0;
    if (!::DeviceIoControl(server.get(), IOCTL_SET_SERVER, &info, sizeof(info), nullptr, 0, &r, nullptr))
    {
        LOG2("set_server_info failed event=%p error=%u", reinterpret_cast<void *>(event.get()), ::GetLastError());
        win32::throw_last_error();
    }
    LOG2("set_server_info event=%p", reinterpret_cast<void *>(event.get()));
}

inline read_io_result read_io_try(win32::handle_view server, CD_IO_COMPLETE *prev, io_msg &msg)
{
    std::memset(&msg.descriptor, 0, sizeof(msg.descriptor));
    DWORD r = 0;
    BOOL ok = ::DeviceIoControl(server.get(), IOCTL_READ_IO, prev, prev ? sizeof(CD_IO_COMPLETE) : 0, &msg.descriptor,
                                sizeof(msg.descriptor) + sizeof(msg.body), &r, nullptr);
    if (ok)
        return read_io_result::got_message;

    auto err = win32::get_last_error();
    if (err == win32::error::io_pending)
        return read_io_result::no_message;
    // READ_IO 在没有消息时会阻塞；停止时由 transport.cancel() 的 CancelIoEx
    // 打断它。ERROR_OPERATION_ABORTED 表示"本次等待被取消"，等价于本轮没有
    // 消息，调用方会回到事件等待并重新评估会话状态（见 design/0001 4.10）。
    if (err == win32::error::operation_aborted)
        return read_io_result::no_message;
    if (err == win32::error::pipe_not_connected || err == win32::error::broken_pipe || err == win32::error::no_data)
        return read_io_result::disconnected;
    LOG("read_io_try: unexpected error %u", static_cast<unsigned>(err));
    throw err;
}
// ── read_exact ────────────────────────────────────────────
// 从管道读取精确字节数。区别于 ReadFile 的"尽量读"语义，
// 这里要求恰好 s 字节，否则返回 false（管道断开或数据不足）。
// 供 pty_signal_reader 与 defterm 的 console_control_forwarder 轮询路径共用。
inline bool read_exact(win32::handle_view p, void *b, DWORD s) noexcept
{
    return win32::read_exact(p, std::span{static_cast<std::byte *>(b), s});
}

// Tag for completing a request where a failed submission is an expected
// disconnect/notification path and must be ignored. Checked completion is the
// default overload; handle ownership transfers must not use the notify form.
struct completion_notification_t
{
};

inline constexpr completion_notification_t completion_notification{};

// Returns false when the client side has already gone away. Callers that
// transfer handle ownership must check this result before releasing a handle.
[[nodiscard]] inline bool complete_io(win32::handle_view server, CD_IO_COMPLETE &comp)
{
    DWORD r = 0;
    if (!::DeviceIoControl(server.get(), IOCTL_COMPLETE_IO, &comp, sizeof(comp), nullptr, 0, &r, nullptr))
    {
        LOG2("complete_io failed error=%u", static_cast<unsigned>(::GetLastError()));
        return false;
    }
    return true;
}

// Notification completion: failure is expected when the client is gone and
// must be ignored, matching conhost's WaitBlock::Notify path.
inline void complete_io(win32::handle_view server, CD_IO_COMPLETE &comp, completion_notification_t)
{
    (void)complete_io(server, comp);
}

// 返回下一次 READ_IO 应携带的 completion：
// - CREATE_OBJECT 在 handler 内同步 complete_io，不能再 piggyback，否则重复完成；
// - 其它请求仍未完成，把当前 completion 作为下一次 READ_IO 的输入。
[[nodiscard]] inline CD_IO_COMPLETE *next_read_completion(io_msg &msg) noexcept
{
    return msg.descriptor.Function == CONSOLE_IO_CREATE_OBJECT ? nullptr : &msg.complete;
}

inline void read_input(win32::handle_view server, LUID identifier, ULONG offset, std::span<BYTE> destination)
{
    if (destination.empty())
        return;

    CD_IO_OPERATION operation{};
    operation.Identifier = identifier;
    operation.Buffer.Data = destination.data();
    operation.Buffer.Size = static_cast<ULONG>(destination.size());
    operation.Buffer.Offset = offset;

    DWORD r = 0;
    if (!::DeviceIoControl(server.get(), IOCTL_READ_INPUT, &operation, sizeof(operation), nullptr, 0, &r, nullptr))
        win32::throw_last_error();
}

// WriteOutput failure is ignored by conhost's ReleaseMessageBuffers (normally
// because the client pipe has closed), so it must not change the completion
// status. Keep the diagnostic log here without giving the caller a false
// impression that it can turn this into a successful response.
inline void write_output(win32::handle_view server, LUID identifier, ULONG offset, std::span<const BYTE> source)
{
    if (source.empty())
        return;

    CD_IO_OPERATION operation{};
    operation.Identifier = identifier;
    operation.Buffer.Data = const_cast<BYTE *>(source.data());
    operation.Buffer.Size = static_cast<ULONG>(source.size());
    operation.Buffer.Offset = offset;

    DWORD r = 0;
    if (!::DeviceIoControl(server.get(), IOCTL_WRITE_OUTPUT, &operation, sizeof(operation), nullptr, 0, &r, nullptr))
    {
        LOG2("write_output failed error=%u", static_cast<unsigned>(::GetLastError()));
    }
}

// ── 准备完成信息 ────────────────────────────────────────────
//
// 覆盖 msg.complete 的全部字段：
//   - Identifier 从 msg.descriptor.Identifier 复制
//   - IoStatus.Status = status（0=成功，负值=NTSTATUS 错误）
//   - IoStatus.Information = info（完成的字节数或句柄值）
//   - Write.Data/Size = data/size（返回给客户端的输出载荷）
//   - Write.Offset = 0（ConDrv 的 Write 偏移恒为 0，不作为参数）
//
// Information 与 Write.Size 是两个独立语义，不能合并成一个参数：Write 为空
// 但 Information 非零的场景确实存在（CREATE_OBJECT 返回句柄值、RAW_WRITE
// 返回写入字节数）。
//
// 生命周期规则：io_msg.complete 通常在下一轮 READ_IO 才交给驱动，因此
// Write.Data 必须指向 msg.body 或其他长生命周期存储；指向栈变量只在
// 同步 complete_io() 期间安全（驱动在 IOCTL 返回前已取走载荷）。
inline void prepare_completion(io_msg &msg, LONG status, ULONG_PTR info, PVOID data, ULONG size) noexcept
{
    msg.complete.Identifier = msg.descriptor.Identifier;
    msg.complete.IoStatus.Status = status;
    msg.complete.IoStatus.Information = info;
    msg.complete.Write.Data = data;
    msg.complete.Write.Size = size;
    msg.complete.Write.Offset = 0;
}

// 消息保存的是 [CONSOLE_MSG_HEADER][ApiMsg]，并且 ApiMsg 必须完整。
template <typename ApiMsg>
[[nodiscard]] inline bool has_in(const io_msg &message) noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    return message.descriptor.InputSize >= sizeof(CONSOLE_MSG_HEADER) + sizeof(ApiMsg);
}

// 调用方在 InputSize 中为 ApiMsg 之后的变长数据预留的字节数。调用前应先
// 用 has_in<ApiMsg>() 校验。
template <typename ApiMsg>
[[nodiscard]] inline std::size_t extra_in(const io_msg &message) noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    const auto fixed = static_cast<std::size_t>(sizeof(CONSOLE_MSG_HEADER) + sizeof(ApiMsg));
    return static_cast<std::size_t>(message.descriptor.InputSize) > fixed
               ? static_cast<std::size_t>(message.descriptor.InputSize) - fixed
               : 0;
}

// 调用方在 OutputSize 中为 ApiMsg 之后的变长数据预留的字节数。
//
// ConDrv 的 OutputSize 从 ApiMsg 起算、**不含 CONSOLE_MSG_HEADER**：
// 客户端把 ApiMsg 与载荷算进缓冲区，header 由驱动自己处理。实测
// PowerShell 的 ReadConsoleInput(1 条) 发来的 OutputSize = 28 = 8 + 1*20，
// 4096 条时是 81928 = 8 + 4096*20。因此这里只能减 sizeof(ApiMsg)；
// 之前按 header+ApiMsg 扣减会把 28 误算成 12 字节，容量变成 0 条记录，
// 客户端永远读不到输入。
template <typename ApiMsg>
[[nodiscard]] inline std::size_t extra_out(const io_msg &message) noexcept
{
    const auto fixed = static_cast<std::size_t>(sizeof(ApiMsg));
    return static_cast<std::size_t>(message.descriptor.OutputSize) > fixed
               ? static_cast<std::size_t>(message.descriptor.OutputSize) - fixed
               : 0;
}

// 输出缓冲区是否至少能放下 ApiMsg 本身。
template <typename ApiMsg>
[[nodiscard]] inline bool has_out(const io_msg &message) noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    return message.descriptor.OutputSize >= sizeof(ApiMsg);
}

// body 中的 [CONSOLE_MSG_HEADER][ApiMsg] 描述符。
template <typename ApiMsg>
[[nodiscard]] inline ApiMsg *api_in(io_msg &message) noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    return reinterpret_cast<ApiMsg *>(message.body + sizeof(CONSOLE_MSG_HEADER));
}

// body 中 API 消息之后的返回数据区。
template <typename ApiMsg>
[[nodiscard]] inline BYTE *api_out(io_msg &message) noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    return message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(ApiMsg);
}

// body 里能放下的返回数据上限，再与 extra_out 取小使用。
template <typename ApiMsg>
[[nodiscard]] inline std::size_t api_out_capacity() noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    return sizeof(io_msg::body) - sizeof(CONSOLE_MSG_HEADER) - sizeof(ApiMsg);
}

// Returns the variable output area for this API. Small outputs stay in the
// fixed message body. Outputs larger than the local body are owned by the
// request's output_payload and are submitted separately with WriteOutput.
// The returned capacity is always extra_out(), never a local 4 KB limit.
template <typename ApiMsg>
[[nodiscard]] inline BYTE *api_output(io_msg &message, std::size_t &capacity)
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    const auto requested = extra_out<ApiMsg>(message);
    if (!message.output_external && requested <= api_out_capacity<ApiMsg>())
    {
        capacity = requested;
        return api_out<ApiMsg>(message);
    }

    message.output_external = true;
    message.output_offset = static_cast<ULONG>(sizeof(ApiMsg));
    if (message.output_payload.size() < requested)
    {
        message.output_payload.resize(requested);
    }
    capacity = requested;
    return message.output_payload.data();
}

// prepare_completion 的返回数据起点：CONSOLE_MSG_HEADER 之后。
[[nodiscard]] inline BYTE *api_body(io_msg &message) noexcept
{
    return message.body + sizeof(CONSOLE_MSG_HEADER);
}

// 无输出载荷的完成：Write 清零，失败分支据此不会回写客户端缓冲区，
// 与 conhost 只在 SUCCEEDED_NTSTATUS 时 WriteOutput 的行为一致。
inline void prepare_completion(io_msg &msg, LONG status = 0, ULONG_PTR info = 0) noexcept
{
    prepare_completion(msg, status, info, nullptr, 0);
}

// 返回体固定为 ApiMsg 时的完成：Information 与 Size 都取 sizeof(ApiMsg)。
template <typename ApiMsg>
inline void prepare_completion(io_msg &msg, LONG status) noexcept
{
    constexpr auto descriptor_size = sizeof(ApiMsg);
    prepare_completion(msg, status, descriptor_size, api_body(msg), descriptor_size);
}

// 返回体为 [ApiMsg][变长数据] 时的完成：Information 只报告变长数据的长度。
// 小输出把固定 ApiMsg 和变长数据一起放在 Write.Data；大输出只通过
// Complete.Write 返回固定 ApiMsg，变长数据在 completion 前由 WriteOutput 写回。
template <typename ApiMsg>
inline void prepare_completion(io_msg &msg, LONG status, ULONG_PTR extra_bytes) noexcept
{
    constexpr auto descriptor_size = sizeof(ApiMsg);
    if (msg.output_external)
    {
        prepare_completion(msg, status, extra_bytes, api_body(msg), descriptor_size);
        return;
    }
    prepare_completion(msg, status, extra_bytes, api_body(msg), descriptor_size + static_cast<ULONG>(extra_bytes));
}

// 返回体为 [ApiMsg][变长数据] 时的完成；保留这个入口是为了让 API 代码明确
// 表达“输出数据在固定描述符之后”，与 conhost 的 GetOutputBuffer/WriteOutput
// 语义一一对应。大输出的固定描述符仍然通过 completion 返回。
template <typename ApiMsg>
inline void prepare_completion_payload(io_msg &msg, LONG status, ULONG_PTR extra_bytes) noexcept
{
    prepare_completion<ApiMsg>(msg, status, extra_bytes);
}

// 请求结束后丢弃一次性的动态 output 状态。source 在 handler 返回后调用；
// pending 请求已经复制/接管自己的 payload，不会受清理影响。
inline void reset_request_payload(io_msg &message) noexcept
{
    message.output_payload.clear();
    message.output_offset = 0;
    message.output_external = false;
    message.input_payload.clear();
    message.input_payload_offset = 0;
}

// 以指定状态直接完成。
inline void reject(io_msg &message, LONG status) noexcept
{
    prepare_completion(message, status);
}

// 同 api_in，但描述符缺失时以非法参数完成并返回 nullptr；调用方习惯写作
// if (!request) { return true; }。
template <typename ApiMsg>
[[nodiscard]] inline ApiMsg *try_api_in(io_msg &message) noexcept
{
    static_assert(std::is_trivially_copyable_v<ApiMsg>);
    if (!has_in<ApiMsg>(message))
    {
        reject(message, error::status_invalid_parameter);
        return nullptr;
    }
    return api_in<ApiMsg>(message);
}

// 请求描述符缺失时直接以非法参数完成。
template <typename ApiMsg>
[[nodiscard]] inline bool require_in(io_msg &message) noexcept
{
    if (has_in<ApiMsg>(message))
    {
        return false;
    }
    reject(message, error::status_invalid_parameter);
    return true;
}

// 返回缓冲区放不下描述符时直接以非法参数完成。
template <typename ApiMsg>
[[nodiscard]] inline bool require_out(io_msg &message) noexcept
{
    if (has_out<ApiMsg>(message))
    {
        return false;
    }
    reject(message, error::status_invalid_parameter);
    return true;
}

// ── completion 自检 ────────────────────────────────────────
// prepare_completion 会把 Identifier 同步为 descriptor.Identifier。若某个
// handler 返回"已完成"却没有调用它，msg.complete 会残留同一缓冲上一轮的
// 标识符（或为全零）。提交前断言这一点，可以把"忘记完成"从静默提交旧结果
// 变成可检测错误。
[[nodiscard]] inline bool completion_matches_descriptor(const io_msg &msg) noexcept
{
    return std::bit_cast<ULONGLONG>(msg.complete.Identifier) == std::bit_cast<ULONGLONG>(msg.descriptor.Identifier);
}

// ── CONNECT 处理 ──────────────────────────────────────────
// 创建客户端句柄对并返回连接信息。
//
// NtOpenFile/NtCreateFile
//   ConDrv 的客户端对象是内核对象，不通过 NT 命名空间暴露。
//   创建它们的唯一方式是 NtOpenFile/NtCreateFile，以 Server 句柄为 RootDirectory、
//   对象名为 \Input / \Output。
//
// CD_CONNECTION_INFORMATION 中 Process 为何复用 Input 句柄值？
//   ConDrv 的 PutHandle/GetHandle 最终调用 ObReferenceObjectByPointer，
//   ULONG_PTR 只是不透明令牌。三个字段可以不互异——原版 conhost 的
//   ProcessHandleList 也只在首次连接时创建 Process 句柄。
//
// accept_connection() 通过出参返回客户端 I/O 句柄：
//   调用方必须保持这些句柄存活。ConDrv 在客户端 I/O 操作时
//   通过已注册的句柄查找对应服务端。若服务端关闭句柄，客户端
//   后续 WriteFile/ReadFile 会收到 ERROR_BROKEN_PIPE。
//
// 提交时机由调用方决定：本函数只填 completion，不调用 complete_io。
//   - 循环还能继续：留给下一轮 READ_IO piggyback，省掉一次 COMPLETE_IO；
//   - 循环马上退出、或 io_msg 是临时对象：必须立即 complete_io，否则
//     载荷随 msg 销毁，客户端永远收不到连接结果。
//
// 注意：回复会覆盖 msg.body（CONNECT 的请求体到这里已解析完毕），调用方
// 在本函数之后不得再引用之前从 msg.body 取得的指针或引用。

// 把 \Input/\Output 句柄写成 CD_CONNECTION_INFORMATION，放进 msg.body 并
// 填充 msg.complete。放 msg.body 而不是栈变量，是因为 completion 可能由
// 下一轮 READ_IO 携带：message_router 的双缓冲保证该缓冲在提交前不被覆盖。
inline void prepare_connection_completion(io_msg &msg, win32::handle_view input, win32::handle_view output,
                                          ULONG_PTR process_token) noexcept
{
    CD_CONNECTION_INFORMATION conn{};
    // ConDrv 会把 Process 原样带回后续消息（含 DISCONNECT）；必须用客户端 pid，
    // 否则 DISCONNECT 指不到进程，进程列表只增不减（fork 42ef837）。
    conn.Process = process_token;
    conn.Input = reinterpret_cast<ULONG_PTR>(input.get());
    conn.Output = reinterpret_cast<ULONG_PTR>(output.get());
    static_assert(sizeof(conn) <= sizeof(msg.body));
    // memcpy 而不是直接 cast 写，避免对 msg.body 做对齐假设。
    std::memcpy(msg.body, &conn, sizeof(conn));
    prepare_completion(msg, 0, sizeof(conn), msg.body, sizeof(conn));
}

inline void accept_connection(win32::handle_view server, io_msg &msg, win32::handle &input, win32::handle &output)
{
    input = condrv::create_client_handle(server, u"\\Input");
    output = condrv::create_client_handle(server, u"\\Output");
    prepare_connection_completion(msg, input.view(), output.view(), msg.descriptor.Process);
}

} // namespace corehost::coreio

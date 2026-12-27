// Raw VT relay through the shared output processor and the ConPTY terminal
// shadow: application output is forwarded verbatim, its local output delta is
// absorbed, LF translation follows DISABLE_NEWLINE_AUTO_RETURN, and an unknown
// sequence forces the next API-driven screen output to repaint the viewport.

#include "conpty_console_surface.hpp"
#include "console_kernel_ingress.hpp"
#include "testing/console_kernel.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include <Windows.h>

namespace
{

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

std::string drain(HANDLE pipe)
{
    std::string result;
    char buffer[512];
    for (;;)
    {
        DWORD available = 0;
        if (::PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) == FALSE || available == 0)
        {
            break;
        }
        DWORD read = 0;
        const auto wanted = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
        if (::ReadFile(pipe, buffer, wanted, &read, nullptr) == FALSE || read == 0)
        {
            break;
        }
        result.append(buffer, read);
    }
    return result;
}

template <typename Ingress>
void write_raw(Ingress &ingress, std::string_view text)
{
    (void)ingress.write_raw(std::span<const char>{text.data(), text.size()});
}

template <typename Api>
void write_console_vt(Api &api, std::u16string_view text)
{
    corehost::coreio::io_msg message{};
    message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG) + text.size() * sizeof(char16_t);
    message.descriptor.OutputSize = sizeof(message.body);
    auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
    header->ApiNumber = ConsolepWriteConsole;
    auto *request = reinterpret_cast<CONSOLE_WRITECONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
    request->Unicode = TRUE;
    std::memcpy(message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG), text.data(),
                text.size() * sizeof(char16_t));
    api.handle(message);
}

bool has_pending_output(corehost::conpty::pipe_carrier &carrier, corehost::console::console_context &context)
{
    return !carrier.compose(context.take_output()).empty();
}

} // namespace

int main()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    win32::event render_event{win32::create_tag, false, false};
    win32::event visibility_event{win32::create_tag, false, false};
    std::atomic<bool> visible{};

    corehost::conpty::pipe_carrier carrier{
        win32::handle_view{write_pipe}, false,  kernel.context(), kernel.shared_state(), render_event.view(),
        visibility_event.view(),        visible};
    corehost::consoleapi::console_api<corehost::conpty::conpty_console_surface> api{
        kernel.screen(), kernel.state(), kernel.input(), objects,
        window,          processes,      payload,        corehost::conpty::conpty_console_surface{carrier}};
    corehost::console::console_kernel_ingress<corehost::conpty::conpty_console_surface> ingress{kernel.context(), api};

    std::unique_lock<win32::srwlock> console_lock{kernel.shared_state().lock()};
    (void)drain(read_pipe);
    carrier.flush_pending_output();
    (void)drain(read_pipe);

    write_raw(ingress, "AB");
    check(drain(read_pipe) == "AB", "raw text is forwarded in full");
    check(kernel.screen().at(0, 0).primary() == u'A' && kernel.screen().at(1, 0).primary() == u'B',
          "raw text is applied locally");
    check(!kernel.screen().has_damage(), "raw text damage is absorbed");
    check(!has_pending_output(carrier, kernel.context()), "raw text is not serialized a second time");

    kernel.state().output_mode |= corehost::interop::win32::enable_virtual_terminal_processing;
    write_console_vt(api, u"CD");
    check(drain(read_pipe) == "CD", "WriteConsole VT text is relayed raw");
    check(!has_pending_output(carrier, kernel.context()), "WriteConsole VT text is not serialized twice");

    const auto cursor_before_partial = kernel.screen().cursor_position();
    write_console_vt(api, u"\x1b[2");
    check(drain(read_pipe) == "\x1b[2", "partial API VT sequence is forwarded immediately");
    check(kernel.screen().cursor_position() == cursor_before_partial, "partial sequence is not applied locally");
    write_raw(ingress, ";1H");
    check(drain(read_pipe) == ";1H", "raw ingress completes the shared parser sequence");
    check(kernel.screen().cursor_x() == 0 && kernel.screen().cursor_y() == 1,
          "split sequence applies locally after completion");

    write_raw(ingress, "\x1b[1;1H");
    check(drain(read_pipe) == "\x1b[1;1H", "raw cursor sequence is forwarded");
    write_raw(ingress, "\r\n");
    check(drain(read_pipe) == "\r\n", "CRLF is forwarded without duplicate CR");
    check(kernel.screen().cursor_x() == 0 && kernel.screen().cursor_y() == 1, "CRLF moves to the next line");

    kernel.state().output_mode |= corehost::interop::win32::disable_newline_auto_return;
    write_raw(ingress, "\x1b[1;3H");
    (void)drain(read_pipe);
    write_raw(ingress, "\n");
    check(drain(read_pipe) == "\n", "newline auto return controls LF translation");
    check(kernel.screen().cursor_x() == 2 && kernel.screen().cursor_y() == 1,
          "LF without auto return keeps the column");
    write_raw(ingress, "\x1b[1;3H");
    (void)drain(read_pipe);
    write_raw(ingress, "\033E");
    check(drain(read_pipe) == "\033E", "NEL is forwarded");
    check(kernel.screen().cursor_x() == 0 && kernel.screen().cursor_y() == 1,
          "NEL returns to the left edge even when LF auto return is disabled");
    kernel.state().output_mode &= ~corehost::interop::win32::disable_newline_auto_return;

    write_raw(ingress, "\x1b]0;T\x07");
    check(drain(read_pipe) == "\x1b]0;T\x07", "raw title sequence is forwarded");
    check(kernel.state().title == u"T", "raw title updates local state");
    check(!has_pending_output(carrier, kernel.context()), "raw title is not serialized a second time");

    write_raw(ingress, "\x1b[?25l");
    check(drain(read_pipe) == "\x1b[?25l" && !kernel.state().cursor().visible,
          "private mode command goes through the mode engine");
    check(!has_pending_output(carrier, kernel.context()), "private mode command is absorbed");
    write_raw(ingress, "\x1b[?25$p");
    check(drain(read_pipe) == "\x1b[?25$p" && kernel.input().empty(),
          "private mode query is forwarded without a local answer");

    write_raw(ingress, "\x1b[?1004lX");
    check(drain(read_pipe) == "\x1b[?1004l\x1b[?1004hX", "mode reassertion stays ordered inside a multi-result batch");
    check(!has_pending_output(carrier, kernel.context()), "multi-result batch output is absorbed");

    write_raw(ingress, "\x1b[?1049h");
    check(drain(read_pipe) == "\x1b[?1049h" && kernel.screen().alternate_active(),
          "raw alternate screen switch is forwarded");
    check(!has_pending_output(carrier, kernel.context()), "raw alternate switch is absorbed");
    write_raw(ingress, "\x1b[?1049l");
    check(drain(read_pipe) == "\x1b[?1049l" && !kernel.screen().alternate_active(),
          "raw alternate screen exit is forwarded");
    check(!has_pending_output(carrier, kernel.context()), "raw alternate exit is absorbed");

    write_raw(ingress, "\x1b[?5x");
    check(drain(read_pipe) == "\x1b[?5x", "unknown sequence is forwarded");
    check(!kernel.screen().has_damage(), "unknown sequence leaves no local damage");

    write_raw(ingress, "\x1b[6n");
    check(drain(read_pipe) == "\x1b[6n", "terminal query is forwarded raw");
    check(kernel.input().empty(), "ConPTY does not generate a local query answer");

    (void)kernel.screen().write_text_lines(u"Z", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                           kernel.state().default_style, kernel.state().auto_wrap(),
                                           kernel.state().scroll_top(), kernel.state().scroll_bottom(), true,
                                           kernel.state().default_hyperlink);
    const auto full = carrier.compose(kernel.context().take_output());
    const std::string full_text{reinterpret_cast<const char *>(full.data()), full.size()};
    check(full_text.find("\x1b[2J") != std::string::npos, "unknown sequence forces a full API repaint");
    check(full_text.find('Z') != std::string::npos, "full repaint includes the API screen change");

    (void)kernel.screen().write_text_lines(u"Q", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                           kernel.state().default_style, kernel.state().auto_wrap(),
                                           kernel.state().scroll_top(), kernel.state().scroll_bottom(), true,
                                           kernel.state().default_hyperlink);
    const auto incremental = carrier.compose(kernel.context().take_output());
    const std::string incremental_text{reinterpret_cast<const char *>(incremental.data()), incremental.size()};
    check(incremental_text.find("\x1b[2J") == std::string::npos, "shadow is known again after the full repaint");
    check(incremental_text.find('Q') != std::string::npos, "incremental API output resumes after resync");

    console_lock.unlock();
    (void)drain(read_pipe);
    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    if (failures != 0)
    {
        std::fprintf(stderr, "raw output relay test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("raw output relay test passed\n");
    return EXIT_SUCCESS;
}

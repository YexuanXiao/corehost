#include "console_api.hpp"
#include "win32/event.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>
#include <cstdlib>

// 测试用的真实输入队列、进程表和 payload 读取器：测试数据都在本地 body 内，
// 不涉及 ConDrv 跨块读取；队列与进程表在无对应 API 的用例里保持为空。
namespace
{
corehost::coreio::input_payload_reader test_payload{win32::handle_view{}};
corehost::coreio::condrv_objects test_objects;
corehost::coreio::window_endpoint test_window;
win32::event test_input_event{win32::create_tag, true, false};
corehost::consoleinput::input_state test_input_state;
corehost::consoleinput::input_channel test_input{test_input_state, test_input_event.view()};
corehost::coreio::process_registry test_processes;

[[nodiscard]] bool write_api_text(corehost::screen::screen_buffer &buffer, corehost::console::console_state &state,
                                  std::u16string_view text)
{
    const auto written = buffer.write_text_lines(text, state.measurement, state.ambiguous_is_wide, state.default_style,
                                                 state.auto_wrap(), state.scroll_top(), state.scroll_bottom(), true,
                                                 state.default_hyperlink);
    return written == text.size();
}

void push_edit(corehost::consoleinput::input_channel &queue, char16_t character)
{
    corehost::consoleinput::key_event key;
    key.character = character;
    queue.push(corehost::consoleinput::input_event{key});
}

struct api_surface_record
{
    int auto_wrap_calls{};
    int cursor_visibility_calls{};
    int mouse_calls{};
    int alternate_calls{};
    bool auto_wrap{};
    bool cursor_visible{};
    bool mouse_input{};
    bool alternate{};
};

struct recording_surface
{
    static constexpr bool owns_terminal_queries = true;

    api_surface_record &record;

    explicit recording_surface(api_surface_record &record_value) noexcept : record{record_value}
    {
    }

    void begin_application_vt() noexcept
    {
    }

    void commit_application_vt(const corehost::vtparser::vt_parse_result &, bool) noexcept
    {
    }

    void end_application_vt() noexcept
    {
    }

    template <typename InputChannel>
    void deliver_terminal_query(corehost::utility::raw_u16string &&, InputChannel &) noexcept
    {
    }

    void on_console_api_auto_wrap(bool enabled) noexcept
    {
        ++record.auto_wrap_calls;
        record.auto_wrap = enabled;
    }

    void on_console_api_cursor_visibility(bool visible) noexcept
    {
        ++record.cursor_visibility_calls;
        record.cursor_visible = visible;
    }

    void on_console_api_mouse_input(bool enabled) noexcept
    {
        ++record.mouse_calls;
        record.mouse_input = enabled;
    }

    void on_console_api_alternate_screen(bool enabled) noexcept
    {
        ++record.alternate_calls;
        record.alternate = enabled;
    }
};
} // namespace

struct console_api_fixture
{
    corehost::screen::screen_buffer buffer;
    corehost::console::console_state state;
    corehost::coreio::condrv_objects api_objects;
    corehost::consoleapi::host_console_api api;
    win32::event input_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state input_storage;
    corehost::consoleinput::input_channel input_queue;
    corehost::coreio::condrv_objects input_objects;
    corehost::consoleapi::host_console_api input_api;

    console_api_fixture()
        : buffer{corehost::interop::cell_extent{8, 2}}, state{8, 2},
          api{buffer,      state,          test_input,   api_objects,
              test_window, test_processes, test_payload, corehost::console::host_console_surface{}},
          input_queue{input_storage, input_queue_event.view()},
          input_api{buffer,      state,          input_queue,  input_objects,
                    test_window, test_processes, test_payload, corehost::console::host_console_surface{}}
    {
        input_queue.push(corehost::consoleinput::input_event{});
    }
};

void write_console_vt(console_api_fixture &fixture, std::u16string_view text)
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
    fixture.api.handle(message);
}

static int run_console_api_output_tests(console_api_fixture &fixture)
{
    auto &buffer = fixture.buffer;
    auto &state = fixture.state;
    auto &api = fixture.api;
    auto &input_queue = fixture.input_queue;
    auto &input_api = fixture.input_api;

    if (!write_api_text(buffer, state, u"AB"))
    {
        std::fprintf(stderr, "write_text failed\n");
        return EXIT_FAILURE;
    }
    if (buffer.at(0, 0).primary() != u'A' || buffer.cursor_x() != 2)
    {
        std::fprintf(stderr, "write_text state failed\n");
        return EXIT_FAILURE;
    }

    corehost::interop::win32::char_info cells[2]{};
    if (api.read_cells(corehost::interop::cell_rect{0, 0, 2, 1}, cells) != 2)
    {
        std::fprintf(stderr, "read_cells failed\n");
        return EXIT_FAILURE;
    }
    if (cells[0].char_data.unicode_char != u'A' || cells[1].char_data.unicode_char != u'B')
    {
        std::fprintf(stderr, "read_cells data failed\n");
        return EXIT_FAILURE;
    }

    api.fill_cells(corehost::interop::cell_rect{2, 0, 3, 1}, u'X', 0x1F);
    if (buffer.at(2, 0).primary() != u'X' || buffer.attr_at(corehost::screen::coord{4, 0}) != 0x1F)
    {
        std::fprintf(stderr, "fill_cells failed\n");
        return EXIT_FAILURE;
    }

    (void)buffer.write_scalar(0, 1, u'A', corehost::screen::cell_style{});
    api.scroll_cells(corehost::interop::make_cell_rect(0, 1, 1, 1), corehost::interop::cell_rect{}, false,
                     corehost::screen::coord{1, 1});
    if (buffer.at(1, 1).primary() != u'A')
    {
        std::fprintf(stderr, "scroll_cells failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg message{};
    message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SCREENBUFFERINFO_MSG);
    message.descriptor.OutputSize = sizeof(message.body);
    auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
    header->ApiNumber = ConsolepGetScreenBufferInfo;
    api.handle(message);
    if (message.complete.IoStatus.Status != 0 ||
        message.complete.IoStatus.Information != sizeof(CONSOLE_SCREENBUFFERINFO_MSG))
    {
        std::fprintf(stderr, "screen buffer info failed\n");
        return EXIT_FAILURE;
    }
    const auto *info =
        reinterpret_cast<const CONSOLE_SCREENBUFFERINFO_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
    if (info->Size.X != 8 || info->Size.Y != 2)
    {
        std::fprintf(stderr, "screen buffer info size failed\n");
        return EXIT_FAILURE;
    }
    // headless 下最大窗口尺寸恒等于 buffer 尺寸，与 conhost 一致。
    if (info->MaximumWindowSize.X != info->Size.X || info->MaximumWindowSize.Y != info->Size.Y)
    {
        std::fprintf(stderr, "screen buffer info maximum window size failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg cursor_message{};
    cursor_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCURSORINFO_MSG);
    cursor_message.descriptor.OutputSize = sizeof(cursor_message.body);
    auto *cursor_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cursor_message.body);
    cursor_header->ApiNumber = ConsolepGetCursorInfo;
    api.handle(cursor_message);
    if (cursor_message.complete.IoStatus.Status != 0)
    {
        std::fprintf(stderr, "cursor info failed\n");
        return EXIT_FAILURE;
    }
    const auto *cursor_info =
        reinterpret_cast<const CONSOLE_GETCURSORINFO_MSG *>(cursor_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (!cursor_info->Visible || cursor_info->CursorSize == 0)
    {
        std::fprintf(stderr, "cursor info payload failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg position_message{};
    position_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETCURSORPOSITION_MSG);
    position_message.descriptor.OutputSize = sizeof(position_message.body);
    auto *position_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(position_message.body);
    position_header->ApiNumber = ConsolepSetCursorPosition;
    auto *position =
        reinterpret_cast<CONSOLE_SETCURSORPOSITION_MSG *>(position_message.body + sizeof(CONSOLE_MSG_HEADER));
    position->CursorPosition = COORD{3, 1};
    api.handle(position_message);
    if (buffer.cursor_x() != 3 || buffer.cursor_y() != 1)
    {
        std::fprintf(stderr, "set cursor position failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg cursor_info_message{};
    cursor_info_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETCURSORINFO_MSG);
    cursor_info_message.descriptor.OutputSize = sizeof(cursor_info_message.body);
    auto *cursor_info_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cursor_info_message.body);
    cursor_info_header->ApiNumber = ConsolepSetCursorInfo;
    auto *cursor_set =
        reinterpret_cast<CONSOLE_SETCURSORINFO_MSG *>(cursor_info_message.body + sizeof(CONSOLE_MSG_HEADER));
    cursor_set->CursorSize = 50;
    cursor_set->Visible = FALSE;
    api.handle(cursor_info_message);
    if (state.cursor().visible || state.cursor().size != 50)
    {
        std::fprintf(stderr, "set cursor info failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg write_message{};
    write_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUT_MSG) +
                                         sizeof(corehost::interop::win32::char_info);
    write_message.descriptor.OutputSize = sizeof(write_message.body);
    auto *write_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(write_message.body);
    write_header->ApiNumber = ConsolepWriteConsoleOutput;
    auto *write_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEOUTPUT_MSG *>(write_message.body + sizeof(CONSOLE_MSG_HEADER));
    write_request->CharRegion = SMALL_RECT{0, 0, 0, 0};
    write_request->Unicode = TRUE;
    auto *write_cell = reinterpret_cast<corehost::interop::win32::char_info *>(
        write_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUT_MSG));
    write_cell->char_data.unicode_char = u'Z';
    write_cell->attributes = 0x07;
    api.handle(write_message);
    if (buffer.at(0, 0).primary() != u'Z')
    {
        std::fprintf(stderr, "write console output failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg read_message{};
    read_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUT_MSG);
    read_message.descriptor.OutputSize =
        sizeof(CONSOLE_READCONSOLEOUTPUT_MSG) + sizeof(corehost::interop::win32::char_info);
    auto *read_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(read_message.body);
    read_header->ApiNumber = ConsolepReadConsoleOutput;
    auto *read_request =
        reinterpret_cast<CONSOLE_READCONSOLEOUTPUT_MSG *>(read_message.body + sizeof(CONSOLE_MSG_HEADER));
    read_request->CharRegion = SMALL_RECT{0, 0, 0, 0};
    read_request->Unicode = TRUE;
    api.handle(read_message);
    if (read_message.complete.IoStatus.Information != sizeof(corehost::interop::win32::char_info) ||
        read_message.complete.Write.Size !=
            sizeof(CONSOLE_READCONSOLEOUTPUT_MSG) + sizeof(corehost::interop::win32::char_info))
    {
        std::fprintf(stderr, "read console output failed\n");
        return EXIT_FAILURE;
    }
    const auto *read_cell = reinterpret_cast<const corehost::interop::win32::char_info *>(
        read_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUT_MSG));
    if (read_cell->char_data.unicode_char != u'Z')
    {
        std::fprintf(stderr, "read console output data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg fill_message{};
    fill_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_FILLCONSOLEOUTPUT_MSG);
    fill_message.descriptor.OutputSize = sizeof(fill_message.body);
    auto *fill_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(fill_message.body);
    fill_header->ApiNumber = ConsolepFillConsoleOutput;
    auto *fill_request =
        reinterpret_cast<CONSOLE_FILLCONSOLEOUTPUT_MSG *>(fill_message.body + sizeof(CONSOLE_MSG_HEADER));
    fill_request->WriteCoord = COORD{1, 1};
    fill_request->ElementType = CONSOLE_REAL_UNICODE;
    fill_request->Element = u'F';
    fill_request->Length = 3;
    api.handle(fill_message);
    if (buffer.at(1, 1).primary() != u'F' || buffer.at(3, 1).primary() != u'F' ||
        fill_message.complete.IoStatus.Information != 3 || fill_request->Length != 3 ||
        fill_message.complete.Write.Size != sizeof(CONSOLE_FILLCONSOLEOUTPUT_MSG))
    {
        std::fprintf(stderr, "fill console output failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg partial_fill_message{};
    partial_fill_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_FILLCONSOLEOUTPUT_MSG);
    partial_fill_message.descriptor.OutputSize = sizeof(partial_fill_message.body);
    auto *partial_fill_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(partial_fill_message.body);
    partial_fill_header->ApiNumber = ConsolepFillConsoleOutput;
    auto *partial_fill_request =
        reinterpret_cast<CONSOLE_FILLCONSOLEOUTPUT_MSG *>(partial_fill_message.body + sizeof(CONSOLE_MSG_HEADER));
    partial_fill_request->WriteCoord = COORD{7, 1};
    partial_fill_request->ElementType = CONSOLE_REAL_UNICODE;
    partial_fill_request->Element = u'G';
    partial_fill_request->Length = 3;
    api.handle(partial_fill_message);
    if (buffer.at(7, 1).primary() != u'G' || partial_fill_request->Length != 1 ||
        partial_fill_message.complete.IoStatus.Information != 1 ||
        partial_fill_message.complete.Write.Size != sizeof(CONSOLE_FILLCONSOLEOUTPUT_MSG))
    {
        std::fprintf(stderr, "partial fill console output failed\n");
        return EXIT_FAILURE;
    }

    constexpr char16_t string_data[]{u'H', u'I'};
    corehost::coreio::io_msg string_message{};
    string_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG) + sizeof(string_data);
    string_message.descriptor.OutputSize = sizeof(string_message.body);
    auto *string_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(string_message.body);
    string_header->ApiNumber = ConsolepWriteConsoleOutputString;
    auto *string_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG *>(string_message.body + sizeof(CONSOLE_MSG_HEADER));
    string_request->WriteCoord = COORD{0, 0};
    string_request->StringType = CONSOLE_REAL_UNICODE;
    string_request->NumRecords = 0;
    std::memcpy(string_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG),
                string_data, sizeof(string_data));
    api.handle(string_message);
    if (buffer.at(0, 0).primary() != u'H' || buffer.at(1, 0).primary() != u'I' || string_request->NumRecords != 2)
    {
        std::fprintf(stderr, "write console output string failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg read_string_message{};
    read_string_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG);
    read_string_message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG) + 2 * sizeof(char16_t);
    auto *read_string_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(read_string_message.body);
    read_string_header->ApiNumber = ConsolepReadConsoleOutputString;
    auto *read_string_request =
        reinterpret_cast<CONSOLE_READCONSOLEOUTPUTSTRING_MSG *>(read_string_message.body + sizeof(CONSOLE_MSG_HEADER));
    read_string_request->ReadCoord = COORD{0, 0};
    read_string_request->StringType = CONSOLE_REAL_UNICODE;
    read_string_request->NumRecords = 0;
    api.handle(read_string_message);
    if (read_string_request->NumRecords != 2 ||
        read_string_message.complete.IoStatus.Information != 2 * sizeof(char16_t) ||
        read_string_message.complete.Write.Size != sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG) + 2 * sizeof(char16_t))
    {
        std::fprintf(stderr, "read console output string failed\n");
        return EXIT_FAILURE;
    }
    const auto *read_string_data = reinterpret_cast<const char16_t *>(
        read_string_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG));
    if (read_string_data[0] != u'H' || read_string_data[1] != u'I')
    {
        std::fprintf(stderr, "read console output string data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg resize_message{};
    resize_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETSCREENBUFFERSIZE_MSG);
    resize_message.descriptor.OutputSize = sizeof(resize_message.body);
    auto *resize_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(resize_message.body);
    resize_header->ApiNumber = ConsolepSetScreenBufferSize;
    auto *resize_request =
        reinterpret_cast<CONSOLE_SETSCREENBUFFERSIZE_MSG *>(resize_message.body + sizeof(CONSOLE_MSG_HEADER));
    // Win32 顺序：先把窗口缩到 4x2，再缩缓冲区到 6x3（缓冲区不能小于窗口）。
    corehost::coreio::io_msg shrink_window_message{};
    shrink_window_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETWINDOWINFO_MSG);
    shrink_window_message.descriptor.OutputSize = sizeof(shrink_window_message.body);
    auto *shrink_window_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(shrink_window_message.body);
    shrink_window_header->ApiNumber = ConsolepSetWindowInfo;
    auto *shrink_window_request =
        reinterpret_cast<CONSOLE_SETWINDOWINFO_MSG *>(shrink_window_message.body + sizeof(CONSOLE_MSG_HEADER));
    shrink_window_request->Absolute = TRUE;
    shrink_window_request->Window = SMALL_RECT{0, 0, 3, 1};
    api.handle(shrink_window_message);
    if (buffer.viewport_size() != corehost::interop::cell_extent{4, 2})
    {
        std::fprintf(stderr, "shrink window before buffer resize failed\n");
        return EXIT_FAILURE;
    }

    resize_request->Size = COORD{6, 3};
    api.handle(resize_message);
    if (buffer.buffer_size() != corehost::interop::cell_extent{6, 3} ||
        buffer.viewport_size() != corehost::interop::cell_extent{4, 2})
    {
        std::fprintf(stderr, "set screen buffer size failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg event_message{};
    event_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETNUMBEROFINPUTEVENTS_MSG);
    event_message.descriptor.OutputSize = sizeof(event_message.body);
    auto *event_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(event_message.body);
    event_header->ApiNumber = ConsolepGetNumberOfInputEvents;
    input_api.handle(event_message);
    if (input_queue.record_count() != 1)
    {
        std::fprintf(stderr, "input event count failed\n");
        return EXIT_FAILURE;
    }
    const auto *event_info =
        reinterpret_cast<const CONSOLE_GETNUMBEROFINPUTEVENTS_MSG *>(event_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (event_info->ReadyEvents != 1)
    {
        std::fprintf(stderr, "input event count wrong\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg read_input_message{};
    read_input_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
    read_input_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
    auto *read_input_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(read_input_message.body);
    read_input_header->ApiNumber = ConsolepGetConsoleInput;
    auto *read_input_request =
        reinterpret_cast<CONSOLE_GETCONSOLEINPUT_MSG *>(read_input_message.body + sizeof(CONSOLE_MSG_HEADER));
    read_input_request->Flags = 0;
    read_input_request->Unicode = TRUE;
    input_api.handle(read_input_message);
    if (read_input_request->NumRecords != 1)
    {
        std::fprintf(stderr, "read console input failed\n");
        return EXIT_FAILURE;
    }
    const auto *read_input_record = reinterpret_cast<const INPUT_RECORD *>(
        read_input_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG));
    if (read_input_record->EventType != KEY_EVENT)
    {
        std::fprintf(stderr, "read console input type failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg code_page_message{};
    code_page_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETCP_MSG);
    code_page_message.descriptor.OutputSize = sizeof(code_page_message.body);
    auto *code_page_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(code_page_message.body);
    code_page_header->ApiNumber = ConsolepSetCP;
    auto *code_page_request =
        reinterpret_cast<CONSOLE_SETCP_MSG *>(code_page_message.body + sizeof(CONSOLE_MSG_HEADER));
    code_page_request->CodePage = 1252;
    code_page_request->Output = FALSE;
    api.handle(code_page_message);
    if (state.input_code_page != 1252)
    {
        std::fprintf(stderr, "set code page failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg get_code_page_message{};
    get_code_page_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCP_MSG);
    get_code_page_message.descriptor.OutputSize = sizeof(get_code_page_message.body);
    auto *get_code_page_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(get_code_page_message.body);
    get_code_page_header->ApiNumber = ConsolepGetCP;
    auto *get_code_page_request =
        reinterpret_cast<CONSOLE_GETCP_MSG *>(get_code_page_message.body + sizeof(CONSOLE_MSG_HEADER));
    get_code_page_request->Output = FALSE;
    api.handle(get_code_page_message);
    if (get_code_page_request->CodePage != 1252)
    {
        std::fprintf(stderr, "get code page failed\n");
        return EXIT_FAILURE;
    }

    code_page_request->CodePage = 850;
    code_page_request->Output = TRUE;
    api.handle(code_page_message);
    if (state.output_code_page != 850)
    {
        std::fprintf(stderr, "set output code page failed\n");
        return EXIT_FAILURE;
    }

    get_code_page_request->Output = TRUE;
    api.handle(get_code_page_message);
    if (get_code_page_request->CodePage != 850)
    {
        std::fprintf(stderr, "get output code page failed\n");
        return EXIT_FAILURE;
    }

    constexpr char16_t title_text[]{u'C', u'H'};
    corehost::coreio::io_msg title_message{};
    title_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETTITLE_MSG) + sizeof(title_text);
    title_message.descriptor.OutputSize = sizeof(title_message.body);
    auto *title_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(title_message.body);
    title_header->ApiNumber = ConsolepSetTitle;
    auto *title_request = reinterpret_cast<CONSOLE_SETTITLE_MSG *>(title_message.body + sizeof(CONSOLE_MSG_HEADER));
    title_request->Unicode = TRUE;
    std::memcpy(title_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETTITLE_MSG), title_text,
                sizeof(title_text));
    api.handle(title_message);
    if (state.title != u"CH")
    {
        std::fprintf(stderr, "set title failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg get_title_message{};
    get_title_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETTITLE_MSG);
    get_title_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETTITLE_MSG) + 2 * sizeof(char16_t);
    auto *get_title_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(get_title_message.body);
    get_title_header->ApiNumber = ConsolepGetTitle;
    auto *get_title_request =
        reinterpret_cast<CONSOLE_GETTITLE_MSG *>(get_title_message.body + sizeof(CONSOLE_MSG_HEADER));
    get_title_request->Unicode = TRUE;
    get_title_request->Original = FALSE;
    api.handle(get_title_message);
    if (get_title_request->TitleLength != 2)
    {
        std::fprintf(stderr, "get title failed\n");
        return EXIT_FAILURE;
    }
    const auto *title_data = reinterpret_cast<const char16_t *>(get_title_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                sizeof(CONSOLE_GETTITLE_MSG));
    if (title_data[0] != u'C' || title_data[1] != u'H')
    {
        std::fprintf(stderr, "get title data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg selection_message{};
    selection_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETSELECTIONINFO_MSG);
    selection_message.descriptor.OutputSize = sizeof(selection_message.body);
    auto *selection_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(selection_message.body);
    selection_header->ApiNumber = ConsolepGetSelectionInfo;
    api.handle(selection_message);
    const auto *selection_info =
        reinterpret_cast<const CONSOLE_GETSELECTIONINFO_MSG *>(selection_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (selection_info->SelectionInfo.dwFlags != 0)
    {
        std::fprintf(stderr, "selection flags unexpected\n");
        return EXIT_FAILURE;
    }

    INPUT_RECORD input_record{};
    input_record.EventType = KEY_EVENT;
    input_record.Event.KeyEvent.bKeyDown = TRUE;
    input_record.Event.KeyEvent.wRepeatCount = 1;
    input_record.Event.KeyEvent.wVirtualKeyCode = 0x41;
    input_record.Event.KeyEvent.uChar.UnicodeChar = u'A';
    corehost::coreio::io_msg write_input_message{};
    write_input_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEINPUT_MSG) + sizeof(input_record);
    write_input_message.descriptor.OutputSize = sizeof(write_input_message.body);
    auto *write_input_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(write_input_message.body);
    write_input_header->ApiNumber = ConsolepWriteConsoleInput;
    auto *write_input_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEINPUT_MSG *>(write_input_message.body + sizeof(CONSOLE_MSG_HEADER));
    write_input_request->NumRecords = 1;
    write_input_request->Unicode = TRUE;
    write_input_request->Append = TRUE;
    auto *write_input_record = reinterpret_cast<INPUT_RECORD *>(write_input_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                sizeof(CONSOLE_WRITECONSOLEINPUT_MSG));
    *write_input_record = input_record;
    input_api.handle(write_input_message);
    if (write_input_request->NumRecords != 1 || input_queue.record_count() != 1)
    {
        std::fprintf(stderr, "write console input failed\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

static int run_console_api_display_tests(console_api_fixture &fixture)
{
    auto &buffer = fixture.buffer;
    auto &state = fixture.state;
    auto &api = fixture.api;
    auto &input_queue = fixture.input_queue;
    auto &input_api = fixture.input_api;

    corehost::screen::screen_buffer scroll_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state scroll_state{4, 2};
    corehost::consoleapi::host_console_api scroll_api{
        scroll_buffer, scroll_state,   test_input,   test_objects,
        test_window,   test_processes, test_payload, corehost::console::host_console_surface{}};
    (void)scroll_buffer.write_scalar(0, 0, u'A', corehost::screen::cell_style{});
    corehost::coreio::io_msg scroll_message{};
    scroll_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SCROLLSCREENBUFFER_MSG);
    scroll_message.descriptor.OutputSize = sizeof(scroll_message.body);
    auto *scroll_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(scroll_message.body);
    scroll_header->ApiNumber = ConsolepScrollScreenBuffer;
    auto *scroll_request =
        reinterpret_cast<CONSOLE_SCROLLSCREENBUFFER_MSG *>(scroll_message.body + sizeof(CONSOLE_MSG_HEADER));
    scroll_request->ScrollRectangle = SMALL_RECT{0, 0, 0, 0};
    scroll_request->ClipRectangle = SMALL_RECT{0, 0, 3, 1};
    scroll_request->Clip = FALSE;
    scroll_request->Unicode = TRUE;
    scroll_request->DestinationOrigin = COORD{1, 0};
    scroll_request->Fill.Char.UnicodeChar = u'X';
    scroll_request->Fill.Attributes = 0x07;
    scroll_api.handle(scroll_message);
    if (scroll_buffer.at(1, 0).primary() != u'A' || scroll_buffer.at(0, 0).primary() != u'X')
    {
        std::fprintf(stderr, "scroll console buffer failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg lang_message{};
    lang_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_LANGID_MSG);
    lang_message.descriptor.OutputSize = sizeof(lang_message.body);
    auto *lang_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(lang_message.body);
    lang_header->ApiNumber = ConsolepGetLangId;
    api.handle(lang_message);
    if (lang_message.complete.IoStatus.Status != corehost::coreio::error::status_not_supported)
    {
        std::fprintf(stderr, "get language id should be unsupported\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer write_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state write_state{4, 2};
    corehost::consoleapi::host_console_api write_api{
        write_buffer, write_state,    test_input,   test_objects,
        test_window,  test_processes, test_payload, corehost::console::host_console_surface{}};
    constexpr char16_t write_text[]{u'O', u'K'};
    corehost::coreio::io_msg write_console_message{};
    write_console_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG) + sizeof(write_text);
    write_console_message.descriptor.OutputSize = sizeof(write_console_message.body);
    auto *write_console_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(write_console_message.body);
    write_console_header->ApiNumber = ConsolepWriteConsole;
    auto *write_console_request =
        reinterpret_cast<CONSOLE_WRITECONSOLE_MSG *>(write_console_message.body + sizeof(CONSOLE_MSG_HEADER));
    write_console_request->Unicode = TRUE;
    std::memcpy(write_console_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG), write_text,
                sizeof(write_text));
    write_api.handle(write_console_message);
    if (write_buffer.at(0, 0).primary() != u'O' || write_buffer.at(1, 0).primary() != u'K' ||
        write_buffer.cursor_x() != 2)
    {
        std::fprintf(stderr, "write console failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer window_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state window_state{8, 2};
    corehost::consoleapi::host_console_api window_api{
        window_buffer, window_state,   test_input,   test_objects,
        test_window,   test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg window_message{};
    window_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETWINDOWINFO_MSG);
    window_message.descriptor.OutputSize = sizeof(window_message.body);
    auto *window_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(window_message.body);
    window_header->ApiNumber = ConsolepSetWindowInfo;
    auto *window_request =
        reinterpret_cast<CONSOLE_SETWINDOWINFO_MSG *>(window_message.body + sizeof(CONSOLE_MSG_HEADER));
    window_request->Absolute = TRUE;
    window_request->Window = SMALL_RECT{0, 0, 3, 1};
    window_api.handle(window_message);
    if (window_buffer.viewport_size() != corehost::interop::cell_extent{4, 2})
    {
        std::fprintf(stderr, "set window info failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg attribute_message{};
    attribute_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETTEXTATTRIBUTE_MSG);
    attribute_message.descriptor.OutputSize = sizeof(attribute_message.body);
    auto *attribute_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(attribute_message.body);
    attribute_header->ApiNumber = ConsolepSetTextAttribute;
    auto *attribute_request =
        reinterpret_cast<CONSOLE_SETTEXTATTRIBUTE_MSG *>(attribute_message.body + sizeof(CONSOLE_MSG_HEADER));
    attribute_request->Attributes = 0x1F;
    api.handle(attribute_message);
    if (state.default_attributes != 0x1F)
    {
        std::fprintf(stderr, "set text attribute failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg read_console_message{};
    read_console_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    read_console_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 3 * sizeof(char16_t);
    auto *read_console_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(read_console_message.body);
    read_console_header->ApiNumber = ConsolepReadConsole;
    auto *read_console_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(read_console_message.body + sizeof(CONSOLE_MSG_HEADER));
    read_console_request->Unicode = TRUE;
    input_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    input_api.handle(read_console_message);
    if (read_console_request->NumBytes != 3 * sizeof(char16_t))
    {
        std::fprintf(stderr, "read console failed\n");
        return EXIT_FAILURE;
    }
    const auto *read_console_data = reinterpret_cast<const char16_t *>(
        read_console_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG));
    if (read_console_data[0] != u'A')
    {
        std::fprintf(stderr, "read console data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg font_message{};
    font_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETFONTSIZE_MSG);
    font_message.descriptor.OutputSize = sizeof(font_message.body);
    auto *font_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(font_message.body);
    font_header->ApiNumber = ConsolepGetFontSize;
    auto *font_request = reinterpret_cast<CONSOLE_GETFONTSIZE_MSG *>(font_message.body + sizeof(CONSOLE_MSG_HEADER));
    font_request->FontIndex = 0;
    api.handle(font_message);
    if (font_request->FontSize.X != 8 || font_request->FontSize.Y != 12)
    {
        std::fprintf(stderr, "get font size failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg current_font_message{};
    current_font_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_CURRENTFONT_MSG);
    current_font_message.descriptor.OutputSize = sizeof(current_font_message.body);
    auto *current_font_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(current_font_message.body);
    current_font_header->ApiNumber = ConsolepGetCurrentFont;
    api.handle(current_font_message);
    const auto *current_font =
        reinterpret_cast<const CONSOLE_CURRENTFONT_MSG *>(current_font_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (current_font->FontSize.X != 8 || current_font->FaceName[0] != u'C')
    {
        std::fprintf(stderr, "get current font data failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer info_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state info_state{8, 2};
    corehost::consoleapi::host_console_api info_api{
        info_buffer, info_state,     test_input,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg info_message{};
    info_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SCREENBUFFERINFO_MSG);
    info_message.descriptor.OutputSize = sizeof(info_message.body);
    auto *info_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(info_message.body);
    info_header->ApiNumber = ConsolepSetScreenBufferInfo;
    auto *info_request =
        reinterpret_cast<CONSOLE_SCREENBUFFERINFO_MSG *>(info_message.body + sizeof(CONSOLE_MSG_HEADER));
    info_request->Size = COORD{6, 3};
    info_request->CursorPosition = COORD{1, 2};
    info_request->ScrollPosition = COORD{0, 0};
    info_request->Attributes = 0x1F;
    info_request->CurrentWindowSize = COORD{4, 2};
    info_request->MaximumWindowSize = COORD{6, 3};
    info_request->PopupAttributes = 0x07;
    // Win32 ColorTable uses BGRI index order; terminal state stores colors in
    // ANSI order with 0x00RRGGBB channels.
    info_request->ColorTable[1] = 0x00332211;
    info_request->ColorTable[4] = 0x00445566;
    info_api.handle(info_message);
    if (info_buffer.buffer_size() != corehost::interop::cell_extent{6, 3} || info_buffer.cursor_x() != 0 ||
        info_buffer.cursor_y() != 0 || info_state.default_attributes != 0x1F ||
        info_buffer.viewport_size() != corehost::interop::cell_extent{4, 2} ||
        info_state.colors.indexed[1] != 0x00665544 || info_state.colors.indexed[4] != 0x00112233)
    {
        std::fprintf(stderr, "set screen buffer info failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg info_get_message{};
    info_get_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SCREENBUFFERINFO_MSG);
    info_get_message.descriptor.OutputSize = sizeof(info_get_message.body);
    auto *info_get_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(info_get_message.body);
    info_get_header->ApiNumber = ConsolepGetScreenBufferInfo;
    info_api.handle(info_get_message);
    if (info_get_message.complete.IoStatus.Status != 0 ||
        info_get_message.complete.IoStatus.Information != sizeof(CONSOLE_SCREENBUFFERINFO_MSG))
    {
        std::fprintf(stderr, "get screen buffer info after set failed\n");
        return EXIT_FAILURE;
    }
    const auto *info_get =
        reinterpret_cast<const CONSOLE_SCREENBUFFERINFO_MSG *>(info_get_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (info_get->ColorTable[1] != 0x00332211 || info_get->ColorTable[4] != 0x00445566)
    {
        std::fprintf(stderr, "screen buffer palette round-trip failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg mouse_input_message{};
    mouse_input_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETMOUSEINFO_MSG);
    mouse_input_message.descriptor.OutputSize = sizeof(mouse_input_message.body);
    auto *mouse_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(mouse_input_message.body);
    mouse_header->ApiNumber = ConsolepGetMouseInfo;
    api.handle(mouse_input_message);
    const auto *mouse_info =
        reinterpret_cast<const CONSOLE_GETMOUSEINFO_MSG *>(mouse_input_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (mouse_info->NumButtons != 5)
    {
        std::fprintf(stderr, "get mouse info data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg set_current_font_message{};
    set_current_font_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_CURRENTFONT_MSG);
    set_current_font_message.descriptor.OutputSize = sizeof(set_current_font_message.body);
    auto *set_current_font_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(set_current_font_message.body);
    set_current_font_header->ApiNumber = ConsolepSetCurrentFont;
    auto *set_current_font_request =
        reinterpret_cast<CONSOLE_CURRENTFONT_MSG *>(set_current_font_message.body + sizeof(CONSOLE_MSG_HEADER));
    set_current_font_request->FontIndex = 0;
    set_current_font_request->FontSize = COORD{10, 20};
    set_current_font_request->FontFamily = 54;
    set_current_font_request->FontWeight = 700;
    set_current_font_request->FaceName[0] = u'X';
    set_current_font_request->FaceName[1] = 0;
    api.handle(set_current_font_message);
    if (state.font_size.width != 10 || state.font_size.height != 20 || state.face_name != u"X")
    {
        std::fprintf(stderr, "set current font failed\n");
        return EXIT_FAILURE;
    }

    static constexpr std::uintptr_t output_object = 1;
    fixture.api_objects.output_objects = std::span<const std::uintptr_t>{&output_object, 1};
    corehost::coreio::io_msg set_mode_message{};
    set_mode_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_MODE_MSG);
    set_mode_message.descriptor.OutputSize = sizeof(set_mode_message.body);
    auto *set_mode_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(set_mode_message.body);
    set_mode_header->ApiNumber = ConsolepSetMode;
    set_mode_message.descriptor.Object = 1;
    auto *set_mode_request = reinterpret_cast<CONSOLE_MODE_MSG *>(set_mode_message.body + sizeof(CONSOLE_MSG_HEADER));
    set_mode_request->Mode = corehost::interop::win32::enable_processed_output |
                             corehost::interop::win32::enable_wrap_at_eol_output |
                             corehost::interop::win32::enable_virtual_terminal_processing;
    api.handle(set_mode_message);
    if (state.output_mode !=
        (corehost::interop::win32::enable_processed_output | corehost::interop::win32::enable_wrap_at_eol_output |
         corehost::interop::win32::enable_virtual_terminal_processing))
    {
        std::fprintf(stderr, "set console mode failed\n");
        return EXIT_FAILURE;
    }
    if (!state.private_mode_enabled(corehost::console::private_mode::auto_wrap))
    {
        std::fprintf(stderr, "output wrap mode did not sync mode 7\n");
        return EXIT_FAILURE;
    }

    set_mode_request->Mode = corehost::interop::win32::enable_processed_output |
                             corehost::interop::win32::enable_virtual_terminal_processing;
    api.handle(set_mode_message);
    if (state.auto_wrap() || state.private_mode_enabled(corehost::console::private_mode::auto_wrap))
    {
        std::fprintf(stderr, "clearing output wrap mode did not clear mode 7\n");
        return EXIT_FAILURE;
    }
    set_mode_request->Mode = corehost::interop::win32::enable_processed_output |
                             corehost::interop::win32::enable_wrap_at_eol_output |
                             corehost::interop::win32::enable_virtual_terminal_processing;
    api.handle(set_mode_message);
    if (!state.auto_wrap() || !state.private_mode_enabled(corehost::console::private_mode::auto_wrap))
    {
        std::fprintf(stderr, "restoring output wrap mode did not restore mode 7\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg get_mode_message{};
    get_mode_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_MODE_MSG);
    get_mode_message.descriptor.OutputSize = sizeof(get_mode_message.body);
    auto *get_mode_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(get_mode_message.body);
    get_mode_header->ApiNumber = ConsolepGetMode;
    get_mode_message.descriptor.Object = 1;
    api.handle(get_mode_message);
    if (reinterpret_cast<const CONSOLE_MODE_MSG *>(get_mode_message.body + sizeof(CONSOLE_MSG_HEADER))->Mode != 0x7)
    {
        std::fprintf(stderr, "get console mode failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg set_display_message{};
    set_display_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETDISPLAYMODE_MSG);
    set_display_message.descriptor.OutputSize = sizeof(set_display_message.body);
    auto *set_display_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(set_display_message.body);
    set_display_header->ApiNumber = ConsolepSetDisplayMode;
    auto *set_display_request =
        reinterpret_cast<CONSOLE_SETDISPLAYMODE_MSG *>(set_display_message.body + sizeof(CONSOLE_MSG_HEADER));
    set_display_request->dwFlags = 1;
    api.handle(set_display_message);
    if (state.display_mode != 1 || set_display_request->ScreenBufferDimensions.X != 6)
    {
        std::fprintf(stderr, "set display mode failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg get_display_message{};
    get_display_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETDISPLAYMODE_MSG);
    get_display_message.descriptor.OutputSize = sizeof(get_display_message.body);
    auto *get_display_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(get_display_message.body);
    get_display_header->ApiNumber = ConsolepGetDisplayMode;
    api.handle(get_display_message);
    if (reinterpret_cast<const CONSOLE_GETDISPLAYMODE_MSG *>(get_display_message.body + sizeof(CONSOLE_MSG_HEADER))
            ->ModeFlags != 1)
    {
        std::fprintf(stderr, "get display mode failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::process_registry processes;
    processes.add(42);
    processes.add(43);
    corehost::consoleapi::host_console_api process_api{
        buffer,      state,     test_input,   test_objects,
        test_window, processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg process_message{};
    process_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG);
    process_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG) + 2 * sizeof(std::uint32_t);
    auto *process_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(process_message.body);
    process_header->ApiNumber = ConsolepGetConsoleProcessList;
    process_api.handle(process_message);
    const auto *process_info =
        reinterpret_cast<const CONSOLE_GETCONSOLEPROCESSLIST_MSG *>(process_message.body + sizeof(CONSOLE_MSG_HEADER));
    const auto *process_data = reinterpret_cast<const std::uint32_t *>(
        process_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG));
    if (process_info->dwProcessCount != 2 || process_data[0] != 43 || process_data[1] != 42)
    {
        std::fprintf(stderr, "get process list data failed\n");
        return EXIT_FAILURE;
    }

    input_queue.push(corehost::consoleinput::input_event{});
    corehost::coreio::io_msg flush_message{};
    flush_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER);
    flush_message.descriptor.OutputSize = sizeof(flush_message.body);
    auto *flush_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(flush_message.body);
    flush_header->ApiNumber = ConsolepFlushInputBuffer;
    input_api.handle(flush_message);
    if (!input_queue.empty())
    {
        std::fprintf(stderr, "flush input buffer failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg set_history_message{};
    set_history_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_HISTORY_MSG);
    set_history_message.descriptor.OutputSize = sizeof(set_history_message.body);
    auto *set_history_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(set_history_message.body);
    set_history_header->ApiNumber = ConsolepSetHistory;
    auto *set_history_request =
        reinterpret_cast<CONSOLE_HISTORY_MSG *>(set_history_message.body + sizeof(CONSOLE_MSG_HEADER));
    set_history_request->HistoryBufferSize = 100;
    set_history_request->NumberOfHistoryBuffers = 8;
    set_history_request->dwFlags = 1;
    api.handle(set_history_message);
    if (state.history_buffer_size != 100)
    {
        std::fprintf(stderr, "set history failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg get_history_message{};
    get_history_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_HISTORY_MSG);
    get_history_message.descriptor.OutputSize = sizeof(get_history_message.body);
    auto *get_history_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(get_history_message.body);
    get_history_header->ApiNumber = ConsolepGetHistory;
    api.handle(get_history_message);
    const auto *history_info =
        reinterpret_cast<const CONSOLE_HISTORY_MSG *>(get_history_message.body + sizeof(CONSOLE_MSG_HEADER));
    if (history_info->HistoryBufferSize != 100 || history_info->NumberOfHistoryBuffers != 8)
    {
        std::fprintf(stderr, "get history data failed\n");
        return EXIT_FAILURE;
    }

    constexpr char16_t newline_text[]{u'A', u'\r', u'\n', u'B'};
    corehost::coreio::io_msg newline_message{};
    newline_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG) + sizeof(newline_text);
    newline_message.descriptor.OutputSize = sizeof(newline_message.body);
    auto *newline_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(newline_message.body);
    newline_header->ApiNumber = ConsolepWriteConsole;
    auto *newline_request =
        reinterpret_cast<CONSOLE_WRITECONSOLE_MSG *>(newline_message.body + sizeof(CONSOLE_MSG_HEADER));
    newline_request->Unicode = TRUE;
    std::memcpy(newline_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG), newline_text,
                sizeof(newline_text));
    write_api.handle(newline_message);
    if (write_buffer.at(0, 1).primary() != u'B')
    {
        std::fprintf(stderr, "write console newline failed\n");
        return EXIT_FAILURE;
    }

    const char ascii_data[]{'P', 'Q'};
    corehost::coreio::io_msg ascii_message{};
    ascii_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG) + sizeof(ascii_data);
    ascii_message.descriptor.OutputSize = sizeof(ascii_message.body);
    auto *ascii_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ascii_message.body);
    ascii_header->ApiNumber = ConsolepWriteConsoleOutputString;
    auto *ascii_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG *>(ascii_message.body + sizeof(CONSOLE_MSG_HEADER));
    ascii_request->WriteCoord = COORD{0, 1};
    ascii_request->StringType = CONSOLE_ASCII;
    ascii_request->NumRecords = 2;
    std::memcpy(ascii_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG),
                ascii_data, sizeof(ascii_data));
    api.handle(ascii_message);
    if (buffer.at(0, 1).primary() != u'P' || buffer.at(1, 1).primary() != u'Q')
    {
        std::fprintf(stderr, "ascii output string failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::condrv_objects active_objects;
    std::vector<std::uintptr_t> active_ids{0x77};
    active_objects.output_objects = active_ids;
    active_objects.alternate_objects = active_ids;
    corehost::consoleapi::host_console_api active_api{
        buffer,      state,          test_input,   active_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg active_message{};
    active_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER);
    active_message.descriptor.OutputSize = sizeof(active_message.body);
    active_message.descriptor.Object = 0x77;
    auto *active_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(active_message.body);
    active_header->ApiNumber = ConsolepSetActiveScreenBuffer;
    active_api.handle(active_message);
    if (!buffer.alternate_active())
    {
        std::fprintf(stderr, "set active screen buffer failed\n");
        return EXIT_FAILURE;
    }
    active_message.descriptor.Object = 0;
    active_api.handle(active_message);
    if (buffer.alternate_active())
    {
        std::fprintf(stderr, "reset active screen buffer failed\n");
        return EXIT_FAILURE;
    }

    win32::event line_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state line_queue_state;
    corehost::consoleinput::input_channel line_queue{line_queue_state, line_queue_event.view()};
    corehost::consoleinput::key_event line_key;
    line_key.character = u'A';
    line_queue.push(corehost::consoleinput::input_event{line_key});
    line_key.character = u'\r';
    line_queue.push(corehost::consoleinput::input_event{line_key});
    line_key.character = u'B';
    line_queue.push(corehost::consoleinput::input_event{line_key});
    corehost::consoleapi::host_console_api line_api{
        buffer,      state,          line_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg line_message{};
    line_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    line_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *line_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(line_message.body);
    line_header->ApiNumber = ConsolepReadConsole;
    auto *line_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(line_message.body + sizeof(CONSOLE_MSG_HEADER));
    line_request->Unicode = TRUE;
    line_api.handle(line_message);
    if (line_queue.record_count() != 1)
    {
        std::fprintf(stderr, "read console unread restore failed\n");
        return EXIT_FAILURE;
    }
    corehost::consoleinput::input_event remaining{};
    if (line_queue.read(std::span<corehost::consoleinput::input_event>{&remaining, 1}) != 1 ||
        remaining.key().character != u'B')
    {
        std::fprintf(stderr, "read console remaining order failed\n");
        return EXIT_FAILURE;
    }

    win32::event line_edit_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state line_edit_queue_state;
    corehost::consoleinput::input_channel line_edit_queue{line_edit_queue_state, line_edit_queue_event.view()};
    push_edit(line_edit_queue, u'A');
    push_edit(line_edit_queue, u'B');
    {
        corehost::consoleinput::key_event key;
        key.key = corehost::consoleinput::virtual_key::left;
        line_edit_queue.push(corehost::consoleinput::input_event{key});
        key = {};
        key.key = corehost::consoleinput::virtual_key::insert;
        line_edit_queue.push(corehost::consoleinput::input_event{key});
    }
    push_edit(line_edit_queue, u'C');
    push_edit(line_edit_queue, u'\r');
    corehost::consoleapi::host_console_api line_edit_api{
        buffer,      state,          line_edit_queue, test_objects,
        test_window, test_processes, test_payload,    corehost::console::host_console_surface{}};
    corehost::coreio::io_msg line_edit_msg{};
    line_edit_msg.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    line_edit_msg.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *line_edit_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(line_edit_msg.body);
    line_edit_header->ApiNumber = ConsolepReadConsole;
    auto *line_edit_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(line_edit_msg.body + sizeof(CONSOLE_MSG_HEADER));
    line_edit_request->Unicode = TRUE;
    const auto *line_edit_output = reinterpret_cast<const char16_t *>(line_edit_msg.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                      sizeof(CONSOLE_READCONSOLE_MSG));
    line_edit_api.handle(line_edit_msg);
    if (line_edit_request->NumBytes != 4 * sizeof(char16_t) || line_edit_output[0] != u'A' ||
        line_edit_output[1] != u'C' || line_edit_output[2] != u'\r' || line_edit_output[3] != u'\n')
    {
        std::fprintf(stderr, "read console insert mode failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer echo_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state echo_state{4, 2};
    win32::event echo_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state echo_queue_state;
    corehost::consoleinput::input_channel echo_queue{echo_queue_state, echo_queue_event.view()};
    corehost::consoleinput::key_event echo_key;
    echo_key.character = u'E';
    echo_queue.push(corehost::consoleinput::input_event{echo_key});
    corehost::consoleapi::host_console_api echo_api{
        echo_buffer, echo_state,     echo_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg echo_message{};
    echo_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    echo_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *echo_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(echo_message.body);
    echo_header->ApiNumber = ConsolepReadConsole;
    auto *echo_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(echo_message.body + sizeof(CONSOLE_MSG_HEADER));
    echo_request->Unicode = TRUE;
    echo_api.handle(echo_message);
    if (echo_buffer.at(0, 0).primary() != u'E' || echo_buffer.cursor_x() != 1)
    {
        std::fprintf(stderr, "read console echo failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer echo_clear_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state echo_clear_state{4, 2};
    win32::event echo_clear_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state echo_clear_queue_state;
    corehost::consoleinput::input_channel echo_clear_queue{echo_clear_queue_state, echo_clear_queue_event.view()};
    push_edit(echo_clear_queue, u'A');
    push_edit(echo_clear_queue, u'B');
    push_edit(echo_clear_queue, u'\b');
    push_edit(echo_clear_queue, u'\r');
    corehost::consoleapi::host_console_api echo_clear_api{
        echo_clear_buffer, echo_clear_state, echo_clear_queue, test_objects,
        test_window,       test_processes,   test_payload,     corehost::console::host_console_surface{}};
    corehost::coreio::io_msg echo_clear_message{};
    echo_clear_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    echo_clear_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *echo_clear_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(echo_clear_message.body);
    echo_clear_header->ApiNumber = ConsolepReadConsole;
    auto *echo_clear_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(echo_clear_message.body + sizeof(CONSOLE_MSG_HEADER));
    echo_clear_request->Unicode = TRUE;
    echo_clear_api.handle(echo_clear_message);
    if (echo_clear_buffer.at(0, 0).primary() != u'A' || !echo_clear_buffer.at(1, 0).is_blank())
    {
        std::fprintf(stderr, "read console backspace echo did not clear the tail cell\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer bottom_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state bottom_state{4, 2};
    win32::event bottom_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state bottom_queue_state;
    corehost::consoleinput::input_channel bottom_queue{bottom_queue_state, bottom_queue_event.view()};
    bottom_buffer.set_cursor_position(0, 1);
    bottom_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    bottom_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    corehost::consoleapi::host_console_api bottom_api{
        bottom_buffer, bottom_state,   bottom_queue, test_objects,
        test_window,   test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg bottom_message{};
    bottom_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    bottom_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *bottom_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(bottom_message.body);
    bottom_header->ApiNumber = ConsolepReadConsole;
    auto *bottom_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(bottom_message.body + sizeof(CONSOLE_MSG_HEADER));
    bottom_request->Unicode = TRUE;
    bottom_api.handle(bottom_message);
    if (bottom_buffer.at(0, 0).primary() != u'A' || bottom_buffer.cursor_y() != 1)
    {
        std::fprintf(stderr, "bottom-line echo did not scroll the command line\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer cluster_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state cluster_state{8, 2};
    cluster_state.measurement = corehost::config::text_measurement::graphemes;
    win32::event cluster_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state cluster_queue_state;
    corehost::consoleinput::input_channel cluster_queue{cluster_queue_state, cluster_queue_event.view()};
    cluster_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'e'}});
    cluster_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\u0301'}});
    corehost::consoleapi::host_console_api cluster_api{
        cluster_buffer, cluster_state,  cluster_queue, test_objects,
        test_window,    test_processes, test_payload,  corehost::console::host_console_surface{}};
    corehost::coreio::io_msg cluster_message{};
    cluster_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    cluster_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *cluster_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cluster_message.body);
    cluster_header->ApiNumber = ConsolepReadConsole;
    auto *cluster_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cluster_message.body + sizeof(CONSOLE_MSG_HEADER));
    cluster_request->Unicode = TRUE;
    cluster_api.handle(cluster_message);
    std::u16string glyph_text;
    cluster_buffer.glyph_at_into(0, 0, glyph_text);
    if (glyph_text != u"e\u0301" || cluster_buffer.cursor_x() != 1)
    {
        std::fprintf(stderr, "combining echo failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer wide_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state wide_state{8, 2};
    wide_state.measurement = corehost::config::text_measurement::wcswidth;
    win32::event wide_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state wide_queue_state;
    corehost::consoleinput::input_channel wide_queue{wide_queue_state, wide_queue_event.view()};
    wide_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\u4E2D'}});
    corehost::consoleapi::host_console_api wide_api{
        wide_buffer, wide_state,     wide_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg wide_message{};
    wide_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    wide_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *wide_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(wide_message.body);
    wide_header->ApiNumber = ConsolepReadConsole;
    auto *wide_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(wide_message.body + sizeof(CONSOLE_MSG_HEADER));
    wide_request->Unicode = TRUE;
    wide_api.handle(wide_message);
    wide_buffer.glyph_at_into(0, 0, glyph_text);
    if (glyph_text != u"\u4E2D" || wide_buffer.cursor_x() != 2)
    {
        std::fprintf(stderr, "wide echo failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer margin_buffer{corehost::interop::cell_extent{8, 2}};
    margin_buffer.set_cursor_position(7, 0);
    corehost::console::console_state margin_state{8, 2};
    margin_state.measurement = corehost::config::text_measurement::wcswidth;
    win32::event margin_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state margin_queue_state;
    corehost::consoleinput::input_channel margin_queue{margin_queue_state, margin_queue_event.view()};
    margin_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\u4E2D'}});
    corehost::consoleapi::host_console_api margin_api{
        margin_buffer, margin_state,   margin_queue, test_objects,
        test_window,   test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg margin_message{};
    margin_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    margin_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *margin_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(margin_message.body);
    margin_header->ApiNumber = ConsolepReadConsole;
    auto *margin_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(margin_message.body + sizeof(CONSOLE_MSG_HEADER));
    margin_request->Unicode = TRUE;
    margin_api.handle(margin_message);
    margin_buffer.glyph_at_into(0, 1, glyph_text);
    if (glyph_text != u"\u4E2D" || margin_buffer.cursor_x() != 2 || margin_buffer.cursor_y() != 1)
    {
        std::fprintf(stderr, "wide echo wrap failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer wrap_off_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state wrap_off_state{4, 2};
    wrap_off_state.output_mode = 0;
    corehost::consoleapi::host_console_api wrap_off_api{
        wrap_off_buffer, wrap_off_state, test_input,   test_objects,
        test_window,     test_processes, test_payload, corehost::console::host_console_surface{}};
    if (write_api_text(wrap_off_buffer, wrap_off_state, u"ABCDE") || wrap_off_buffer.at(0, 0).primary() != u'A' ||
        wrap_off_buffer.at(3, 0).primary() != u'D' || wrap_off_buffer.at(0, 1).text_unit() != u' ')
    {
        std::fprintf(stderr, "wrap disabled failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer wrap_on_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state wrap_on_state{4, 2};
    wrap_on_state.output_mode = corehost::interop::win32::enable_wrap_at_eol_output;
    corehost::consoleapi::host_console_api wrap_on_api{
        wrap_on_buffer, wrap_on_state,  test_input,   test_objects,
        test_window,    test_processes, test_payload, corehost::console::host_console_surface{}};
    const auto wrap_on_result = write_api_text(wrap_on_buffer, wrap_on_state, u"ABCDE");
    if (!wrap_on_result || wrap_on_buffer.at(0, 1).primary() != u'E')
    {
        std::fprintf(stderr, "wrap enabled failed: result=%d cell=%04x cursor=%zu,%zu\n",
                     static_cast<int>(wrap_on_result), static_cast<unsigned>(wrap_on_buffer.at(0, 1).primary()),
                     wrap_on_buffer.cursor_x(), wrap_on_buffer.cursor_y());
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer zero_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state zero_state{8, 2};
    zero_state.measurement = corehost::config::text_measurement::wcswidth;
    win32::event zero_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state zero_queue_state;
    corehost::consoleinput::input_channel zero_queue{zero_queue_state, zero_queue_event.view()};
    zero_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\u0301'}});
    corehost::consoleapi::host_console_api zero_api{
        zero_buffer, zero_state,     zero_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg zero_message{};
    zero_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    zero_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *zero_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(zero_message.body);
    zero_header->ApiNumber = ConsolepReadConsole;
    auto *zero_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(zero_message.body + sizeof(CONSOLE_MSG_HEADER));
    zero_request->Unicode = TRUE;
    zero_api.handle(zero_message);
    zero_buffer.glyph_at_into(0, 0, glyph_text);
    if (glyph_text != u" " || zero_buffer.cursor_x() != 0)
    {
        std::fprintf(stderr, "zero width echo failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg font_size_message{};
    font_size_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETFONTSIZE_MSG);
    font_size_message.descriptor.OutputSize = sizeof(font_size_message.body);
    auto *font_size_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(font_size_message.body);
    font_size_header->ApiNumber = ConsolepGetFontSize;
    auto *font_size_request =
        reinterpret_cast<CONSOLE_GETFONTSIZE_MSG *>(font_size_message.body + sizeof(CONSOLE_MSG_HEADER));
    font_size_request->FontIndex = 0;
    api.handle(font_size_message);
    if (font_size_request->FontSize.X != 10 || font_size_request->FontSize.Y != 20)
    {
        std::fprintf(stderr, "get font size failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer history_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state history_state{4, 2};
    corehost::consoleapi::host_console_api history_api{
        history_buffer, history_state,  test_input,   test_objects,
        test_window,    test_processes, test_payload, corehost::console::host_console_surface{}};
    history_state.add_command(u"cmd");
    corehost::coreio::io_msg history_length_message{};
    history_length_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCOMMANDHISTORYLENGTH_MSG);
    history_length_message.descriptor.OutputSize = sizeof(history_length_message.body);
    auto *history_length_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(history_length_message.body);
    history_length_header->ApiNumber = ConsolepGetCommandHistoryLength;
    auto *history_length_request = reinterpret_cast<CONSOLE_GETCOMMANDHISTORYLENGTH_MSG *>(history_length_message.body +
                                                                                           sizeof(CONSOLE_MSG_HEADER));
    history_length_request->Unicode = TRUE;
    history_api.handle(history_length_message);
    if (history_length_request->CommandHistoryLength != 8)
    {
        std::fprintf(stderr, "command history length failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg history_message{};
    history_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCOMMANDHISTORY_MSG);
    history_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCOMMANDHISTORY_MSG) + 4 * sizeof(char16_t);
    auto *history_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(history_message.body);
    history_header->ApiNumber = ConsolepGetCommandHistory;
    auto *history_request =
        reinterpret_cast<CONSOLE_GETCOMMANDHISTORY_MSG *>(history_message.body + sizeof(CONSOLE_MSG_HEADER));
    history_request->Unicode = TRUE;
    history_api.handle(history_message);
    const auto *history_text = reinterpret_cast<const char16_t *>(history_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                  sizeof(CONSOLE_GETCOMMANDHISTORY_MSG));
    if (history_text[0] != u'c' || history_text[2] != u'd' || history_text[3] != 0)
    {
        std::fprintf(stderr, "get command history data failed\n");
        return EXIT_FAILURE;
    }

    constexpr char16_t alias_source[]{u'x'};
    constexpr char16_t alias_target[]{u'y'};
    constexpr char16_t alias_exe[]{u'c', u'm', u'd'};
    corehost::coreio::io_msg add_alias_message{};
    add_alias_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_ADDALIAS_MSG) +
                                             (sizeof(alias_source) + sizeof(alias_target) + sizeof(alias_exe));
    add_alias_message.descriptor.OutputSize = sizeof(add_alias_message.body);
    auto *add_alias_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(add_alias_message.body);
    add_alias_header->ApiNumber = ConsolepAddAlias;
    auto *add_alias_request =
        reinterpret_cast<CONSOLE_ADDALIAS_MSG *>(add_alias_message.body + sizeof(CONSOLE_MSG_HEADER));
    add_alias_request->SourceLength = 1;
    add_alias_request->TargetLength = 1;
    add_alias_request->ExeLength = 3;
    add_alias_request->Unicode = TRUE;
    auto *alias_data = reinterpret_cast<char16_t *>(add_alias_request + 1);
    std::memcpy(alias_data, alias_exe, sizeof(alias_exe));
    std::memcpy(alias_data + 3, alias_source, sizeof(alias_source));
    std::memcpy(alias_data + 4, alias_target, sizeof(alias_target));
    api.handle(add_alias_message);
    if (state.aliases.size() != 1)
    {
        std::fprintf(stderr, "add alias failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg get_alias_message{};
    get_alias_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIAS_MSG) + sizeof(alias_source) + sizeof(alias_exe);
    get_alias_message.descriptor.OutputSize = sizeof(CONSOLE_GETALIAS_MSG) + 2 * sizeof(char16_t);
    auto *get_alias_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(get_alias_message.body);
    get_alias_header->ApiNumber = ConsolepGetAlias;
    auto *get_alias_request =
        reinterpret_cast<CONSOLE_GETALIAS_MSG *>(get_alias_message.body + sizeof(CONSOLE_MSG_HEADER));
    get_alias_request->SourceLength = 1;
    get_alias_request->ExeLength = 3;
    get_alias_request->Unicode = TRUE;
    auto *get_alias_data = reinterpret_cast<char16_t *>(get_alias_request + 1);
    std::memcpy(get_alias_data, alias_exe, sizeof(alias_exe));
    std::memcpy(get_alias_data + 3, alias_source, sizeof(alias_source));
    api.handle(get_alias_message);
    if (get_alias_request->TargetLength != sizeof(char16_t) * 2 || get_alias_data[0] != u'y')
    {
        std::fprintf(stderr, "get alias failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg aliases_length_message{};
    aliases_length_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASESLENGTH_MSG);
    aliases_length_message.descriptor.OutputSize = sizeof(aliases_length_message.body);
    auto *aliases_length_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(aliases_length_message.body);
    aliases_length_header->ApiNumber = ConsolepGetAliasesLength;
    auto *aliases_length_request =
        reinterpret_cast<CONSOLE_GETALIASESLENGTH_MSG *>(aliases_length_message.body + sizeof(CONSOLE_MSG_HEADER));
    aliases_length_request->Unicode = TRUE;
    api.handle(aliases_length_message);
    if (aliases_length_request->AliasesLength != 8)
    {
        std::fprintf(stderr, "aliases length failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg aliases_message{};
    aliases_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASES_MSG);
    aliases_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASES_MSG) + 8;
    auto *aliases_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(aliases_message.body);
    aliases_header->ApiNumber = ConsolepGetAliases;
    auto *aliases_request =
        reinterpret_cast<CONSOLE_GETALIASES_MSG *>(aliases_message.body + sizeof(CONSOLE_MSG_HEADER));
    aliases_request->Unicode = TRUE;
    api.handle(aliases_message);
    if (aliases_request->AliasesBufferLength != 8)
    {
        std::fprintf(stderr, "get aliases failed\n");
        return EXIT_FAILURE;
    }
    const auto *aliases_text = reinterpret_cast<const char16_t *>(aliases_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                  sizeof(CONSOLE_GETALIASES_MSG));
    if (aliases_text[0] != u'x' || aliases_text[1] != u'=' || aliases_text[2] != u'y' || aliases_text[3] != 0)
    {
        std::fprintf(stderr, "get aliases data failed\n");
        return EXIT_FAILURE;
    }

    add_alias_request->SourceLength = 1;
    add_alias_request->TargetLength = 1;
    add_alias_request->ExeLength = 3;
    add_alias_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_ADDALIAS_MSG) +
                                             sizeof(alias_exe) + sizeof(alias_source) + sizeof(alias_target);
    std::memcpy(alias_data, alias_exe, sizeof(alias_exe));
    std::memcpy(alias_data + 3, u"z", sizeof(char16_t));
    std::memcpy(alias_data + 4, u"w", sizeof(char16_t));
    api.handle(add_alias_message);
    if (state.aliases.size() != 2)
    {
        std::fprintf(stderr, "add second alias failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg exes_message{};
    exes_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASEXES_MSG);
    exes_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASEXES_MSG) + 8;
    auto *exes_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(exes_message.body);
    exes_header->ApiNumber = ConsolepGetAliasExes;
    auto *exes_request = reinterpret_cast<CONSOLE_GETALIASEXES_MSG *>(exes_message.body + sizeof(CONSOLE_MSG_HEADER));
    exes_request->Unicode = TRUE;
    api.handle(exes_message);
    if (exes_request->AliasExesBufferLength != 8)
    {
        std::fprintf(stderr, "get alias exes failed\n");
        return EXIT_FAILURE;
    }
    const auto *exes_text = reinterpret_cast<const char16_t *>(exes_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                               sizeof(CONSOLE_GETALIASEXES_MSG));
    if (exes_text[0] != u'c' || exes_text[1] != u'm' || exes_text[2] != u'd' || exes_text[3] != 0)
    {
        std::fprintf(stderr, "get alias exes data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg console_window_message{};
    console_window_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEWINDOW_MSG64);
    console_window_message.descriptor.OutputSize = sizeof(console_window_message.body);
    auto *console_window_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(console_window_message.body);
    console_window_header->ApiNumber = ConsolepGetConsoleWindow;
    api.handle(console_window_message);
    if (reinterpret_cast<const CONSOLE_GETCONSOLEWINDOW_MSG64 *>(console_window_message.body +
                                                                 sizeof(CONSOLE_MSG_HEADER))
            ->hwnd != 0)
    {
        std::fprintf(stderr, "get console window failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::window_endpoint window_handle_window;
    window_handle_window.hwnd = 0x55;
    corehost::consoleapi::host_console_api window_handle_api{buffer,
                                                             state,
                                                             test_input,
                                                             test_objects,
                                                             window_handle_window,
                                                             test_processes,
                                                             test_payload,
                                                             corehost::console::host_console_surface{}};
    window_handle_api.handle(console_window_message);
    if (reinterpret_cast<const CONSOLE_GETCONSOLEWINDOW_MSG64 *>(console_window_message.body +
                                                                 sizeof(CONSOLE_MSG_HEADER))
            ->hwnd != reinterpret_cast<HWND>(0x55))
    {
        std::fprintf(stderr, "get console window handle failed\n");
        return EXIT_FAILURE;
    }

    win32::event mouse_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state mouse_queue_state;
    corehost::consoleinput::input_channel mouse_queue{mouse_queue_state, mouse_queue_event.view()};
    corehost::consoleinput::input_event mouse_event{corehost::consoleinput::mouse_event{4, 2, 1, 0, 0}};
    mouse_queue.push(std::move(mouse_event));
    corehost::consoleapi::host_console_api mouse_api{
        buffer,      state,          mouse_queue,  test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg mouse_record_message{};
    mouse_record_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
    mouse_record_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
    auto *mouse_record_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(mouse_record_message.body);
    mouse_record_header->ApiNumber = ConsolepGetConsoleInput;
    mouse_api.handle(mouse_record_message);
    const auto *mouse_record = reinterpret_cast<const INPUT_RECORD *>(
        mouse_record_message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG));
    if (mouse_record->EventType != MOUSE_EVENT || mouse_record->Event.MouseEvent.dwMousePosition.X != 4 ||
        mouse_record->Event.MouseEvent.dwButtonState != 1)
    {
        std::fprintf(stderr, "read mouse input data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::condrv_objects mode_objects;
    mode_objects.input_object = 0x55;
    std::vector<std::uintptr_t> mode_input_ids{0x55};
    mode_objects.input_objects = mode_input_ids;
    corehost::consoleapi::host_console_api mode_api{
        buffer,      state,          test_input,   mode_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    set_mode_message.descriptor.Object = 0x55;
    set_mode_request->Mode = corehost::interop::win32::enable_virtual_terminal_input |
                             corehost::interop::win32::enable_extended_flags |
                             corehost::interop::win32::enable_insert_mode;
    mode_api.handle(set_mode_message);
    if (!state.virtual_terminal_input() || !state.input_insert_mode())
    {
        std::fprintf(stderr, "set input mode private failed\n");
        return EXIT_FAILURE;
    }
    get_mode_message.descriptor.Object = 0x55;
    mode_api.handle(get_mode_message);
    if ((reinterpret_cast<const CONSOLE_MODE_MSG *>(get_mode_message.body + sizeof(CONSOLE_MSG_HEADER))->Mode &
         corehost::interop::win32::enable_extended_flags) == 0)
    {
        std::fprintf(stderr, "get input mode extended failed\n");
        return EXIT_FAILURE;
    }

    // 1004 是 VT 焦点输入模式，不由 ENABLE_WINDOW_INPUT 设置或清除。
    {
        const auto saved_input_mode = state.input_mode;
        const auto saved_focus_mode = state.private_mode_enabled(corehost::console::private_mode::focus_events);
        (void)state.set_private_mode(corehost::console::private_mode::focus_events, false);
        set_mode_request->Mode = corehost::interop::win32::enable_window_input;
        mode_api.handle(set_mode_message);
        if (state.private_mode_enabled(corehost::console::private_mode::focus_events))
        {
            std::fprintf(stderr, "ENABLE_WINDOW_INPUT must not set mode 1004\n");
            return EXIT_FAILURE;
        }
        set_mode_request->Mode = saved_input_mode;
        mode_api.handle(set_mode_message);
        (void)state.set_private_mode(corehost::console::private_mode::focus_events, saved_focus_mode);
    }
    const auto previous_input_mode = state.input_mode;
    set_mode_message.descriptor.Object = 0x55;
    set_mode_request->Mode = 0x4000;
    mode_api.handle(set_mode_message);
    if (set_mode_message.complete.IoStatus.Status == 0 || state.input_mode != previous_input_mode)
    {
        std::fprintf(stderr, "invalid input mode mutated state\n");
        return EXIT_FAILURE;
    }
    set_mode_message.descriptor.Object = 1;
    set_mode_request->Mode = 0x100;
    api.handle(set_mode_message);
    if (set_mode_message.complete.IoStatus.Status == 0)
    {
        std::fprintf(stderr, "invalid output mode accepted\n");
        return EXIT_FAILURE;
    }

    // Console API mode changes must reach the environment Surface without
    // mutating the application private-mode state for ENABLE_MOUSE_INPUT.
    {
        const auto saved_output_mode = state.output_mode;
        const auto saved_input_mode = state.input_mode;
        const auto saved_input_private_mode = state.input_private_mode;
        const auto saved_auto_wrap = state.private_mode_enabled(corehost::console::private_mode::auto_wrap);
        std::vector<std::uintptr_t> tracked_output_ids{0x66, 0x77};
        std::vector<std::uintptr_t> tracked_alternate_ids{0x77};
        const auto saved_alternate_changed = state.output.alternate_changed;
        const auto saved_cursor_visible = state.cursor().visible;
        const auto saved_cursor_size = state.cursor().size;
        const auto saved_buffer_alternate = buffer.alternate_active();
        mode_objects.output_objects = tracked_output_ids;

        api_surface_record record;
        corehost::consoleapi::console_api<recording_surface> tracked_api{
            buffer,      state,          test_input,   mode_objects,
            test_window, test_processes, test_payload, recording_surface{record}};

        state.input_mode = 0;
        state.input_private_mode = 0;
        set_mode_message.descriptor.Object = 0x55;
        set_mode_request->Mode = corehost::interop::win32::enable_mouse_input;
        tracked_api.handle(set_mode_message);
        if (record.mouse_calls != 1 || !record.mouse_input)
        {
            std::fprintf(stderr, "ENABLE_MOUSE_INPUT Surface sync missing\n");
            return EXIT_FAILURE;
        }
        set_mode_request->Mode = 0;
        tracked_api.handle(set_mode_message);
        if (record.mouse_calls != 2 || record.mouse_input)
        {
            std::fprintf(stderr, "ENABLE_MOUSE_INPUT disable Surface sync missing\n");
            return EXIT_FAILURE;
        }

        state.input_mode = 0;
        state.input_private_mode = 0;
        set_mode_request->Mode =
            corehost::interop::win32::enable_mouse_input | corehost::interop::win32::enable_quick_edit_mode;
        tracked_api.handle(set_mode_message);
        if (record.mouse_calls != 2)
        {
            std::fprintf(stderr, "quick edit must suppress effective mouse input sync\n");
            return EXIT_FAILURE;
        }

        (void)state.set_private_mode(corehost::console::private_mode::auto_wrap, true);
        state.output_mode |= corehost::interop::win32::enable_wrap_at_eol_output;
        record.auto_wrap_calls = 0;
        set_mode_message.descriptor.Object = 0x66;
        set_mode_request->Mode = corehost::interop::win32::enable_processed_output;
        tracked_api.handle(set_mode_message);
        if (record.auto_wrap_calls != 1 || record.auto_wrap)
        {
            std::fprintf(stderr, "ENABLE_WRAP_AT_EOL_OUTPUT Surface sync missing\n");
            return EXIT_FAILURE;
        }

        // 第二个 output handle 必须同样被识别为 output，而不是 input。
        set_mode_message.descriptor.Object = 0x77;
        set_mode_request->Mode = 0;
        tracked_api.handle(set_mode_message);
        if (set_mode_message.complete.IoStatus.Status != 0)
        {
            std::fprintf(stderr, "second output handle was not accepted\n");
            return EXIT_FAILURE;
        }

        corehost::coreio::io_msg cursor_info_message{};
        cursor_info_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETCURSORINFO_MSG);
        cursor_info_message.descriptor.OutputSize = sizeof(cursor_info_message.body);
        auto *cursor_info_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cursor_info_message.body);
        cursor_info_header->ApiNumber = ConsolepSetCursorInfo;
        auto *cursor_set =
            reinterpret_cast<CONSOLE_SETCURSORINFO_MSG *>(cursor_info_message.body + sizeof(CONSOLE_MSG_HEADER));
        cursor_set->CursorSize = 50;
        cursor_set->Visible = FALSE;
        const auto visibility_calls = record.cursor_visibility_calls;
        tracked_api.handle(cursor_info_message);
        if (record.cursor_visibility_calls != visibility_calls + 1 || record.cursor_visible)
        {
            std::fprintf(stderr, "SetConsoleCursorInfo Surface sync missing\n");
            return EXIT_FAILURE;
        }

        mode_objects.alternate_objects = tracked_alternate_ids;
        corehost::coreio::io_msg active_message{};
        active_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER);
        active_message.descriptor.OutputSize = sizeof(active_message.body);
        active_message.descriptor.Object = 0x77;
        auto *active_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(active_message.body);
        active_header->ApiNumber = ConsolepSetActiveScreenBuffer;
        tracked_api.handle(active_message);
        if (record.alternate_calls != 1 || !record.alternate || !buffer.alternate_active())
        {
            std::fprintf(stderr, "SetConsoleActiveScreenBuffer Surface sync missing\n");
            return EXIT_FAILURE;
        }
        active_message.descriptor.Object = 0;
        tracked_api.handle(active_message);
        if (record.alternate_calls != 2 || record.alternate || buffer.alternate_active())
        {
            std::fprintf(stderr, "SetConsoleActiveScreenBuffer main sync missing\n");
            return EXIT_FAILURE;
        }

        state.input_mode = saved_input_mode;
        state.input_private_mode = saved_input_private_mode;
        (void)state.set_private_mode(corehost::console::private_mode::auto_wrap, saved_auto_wrap);
        state.output_mode = saved_output_mode;
        buffer.set_alternate(saved_buffer_alternate);
        state.cursor().visible = saved_cursor_visible;
        state.cursor().size = saved_cursor_size;
        state.output.alternate_changed = saved_alternate_changed;
        mode_objects.output_objects = {};
        mode_objects.alternate_objects = {};
    }

    win32::event initial_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state initial_queue_state;
    corehost::consoleinput::input_channel initial_queue{initial_queue_state, initial_queue_event.view()};
    initial_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    corehost::screen::screen_buffer initial_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state initial_state{4, 2};
    corehost::consoleapi::host_console_api initial_api{
        initial_buffer, initial_state,  initial_queue, test_objects,
        test_window,    test_processes, test_payload,  corehost::console::host_console_surface{}};
    corehost::coreio::io_msg initial_message{};
    initial_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    initial_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 4 * sizeof(char16_t);
    auto *initial_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(initial_message.body);
    initial_header->ApiNumber = ConsolepReadConsole;
    auto *initial_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(initial_message.body + sizeof(CONSOLE_MSG_HEADER));
    initial_request->Unicode = TRUE;
    initial_request->InitialNumBytes = sizeof(char16_t);
    *reinterpret_cast<char16_t *>(initial_request + 1) = u'Z';
    initial_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    initial_api.handle(initial_message);
    if (initial_request->NumBytes != 4 * sizeof(char16_t))
    {
        std::fprintf(stderr, "read console initial data failed\n");
        return EXIT_FAILURE;
    }
    const auto *initial_output = reinterpret_cast<const char16_t *>(initial_request + 1);
    if (initial_output[0] != u'Z' || initial_output[1] != u'A')
    {
        std::fprintf(stderr, "read console initial data content failed\n");
        return EXIT_FAILURE;
    }

    win32::event wakeup_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state wakeup_queue_state;
    corehost::consoleinput::input_channel wakeup_queue{wakeup_queue_state, wakeup_queue_event.view()};
    wakeup_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\x01'}});
    corehost::screen::screen_buffer wakeup_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state wakeup_state{4, 2};
    corehost::consoleapi::host_console_api wakeup_api{
        wakeup_buffer, wakeup_state,   wakeup_queue, test_objects,
        test_window,   test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg wakeup_message{};
    wakeup_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    wakeup_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 3 * sizeof(char16_t);
    auto *wakeup_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(wakeup_message.body);
    wakeup_header->ApiNumber = ConsolepReadConsole;
    auto *wakeup_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(wakeup_message.body + sizeof(CONSOLE_MSG_HEADER));
    wakeup_request->Unicode = TRUE;
    wakeup_request->CtrlWakeupMask = 1;
    wakeup_api.handle(wakeup_message);
    if (wakeup_request->NumBytes != 3 * sizeof(char16_t))
    {
        std::fprintf(stderr, "read console ctrl wakeup failed\n");
        return EXIT_FAILURE;
    }
    const auto *wakeup_output = reinterpret_cast<const char16_t *>(wakeup_request + 1);
    if (wakeup_output[0] != u'\x01')
    {
        std::fprintf(stderr, "read console ctrl wakeup data failed\n");
        return EXIT_FAILURE;
    }

    const char title_ascii[]{'H', 'i'};
    corehost::coreio::io_msg set_title_message{};
    set_title_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_SETTITLE_MSG) + sizeof(title_ascii);
    set_title_message.descriptor.OutputSize = sizeof(set_title_message.body);
    auto *set_title_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(set_title_message.body);
    set_title_header->ApiNumber = ConsolepSetTitle;
    auto *set_title_request =
        reinterpret_cast<CONSOLE_SETTITLE_MSG *>(set_title_message.body + sizeof(CONSOLE_MSG_HEADER));
    set_title_request->Unicode = FALSE;
    std::memcpy(set_title_request + 1, title_ascii, sizeof(title_ascii));
    api.handle(set_title_message);
    if (state.title != u"Hi")
    {
        std::fprintf(stderr, "set ascii title failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg ascii_title_message{};
    ascii_title_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETTITLE_MSG);
    ascii_title_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETTITLE_MSG) + 2;
    auto *ascii_title_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ascii_title_message.body);
    ascii_title_header->ApiNumber = ConsolepGetTitle;
    auto *ascii_title_request =
        reinterpret_cast<CONSOLE_GETTITLE_MSG *>(ascii_title_message.body + sizeof(CONSOLE_MSG_HEADER));
    ascii_title_request->Unicode = FALSE;
    api.handle(ascii_title_message);
    if (ascii_title_request->TitleLength != 2)
    {
        std::fprintf(stderr, "get ascii title failed\n");
        return EXIT_FAILURE;
    }
    const auto *title_output = reinterpret_cast<const char *>(ascii_title_request + 1);
    if (title_output[0] != 'H' || title_output[1] != 'i')
    {
        std::fprintf(stderr, "get ascii title data failed\n");
        return EXIT_FAILURE;
    }

    add_alias_request->TargetLength = 0;
    add_alias_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_ADDALIAS_MSG) + sizeof(alias_exe) + sizeof(alias_source);
    std::memcpy(alias_data, alias_exe, sizeof(alias_exe));
    std::memcpy(alias_data + 3, alias_source, sizeof(alias_source));
    api.handle(add_alias_message);
    if (state.aliases.size() != 1)
    {
        std::fprintf(stderr, "delete alias failed\n");
        return EXIT_FAILURE;
    }
    std::memcpy(alias_data, alias_exe, sizeof(alias_exe));
    std::memcpy(alias_data + 3, u"z", sizeof(char16_t));
    api.handle(add_alias_message);
    if (!state.aliases.empty())
    {
        std::fprintf(stderr, "delete second alias failed\n");
        return EXIT_FAILURE;
    }

    win32::event write_mouse_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state write_mouse_queue_state;
    corehost::consoleinput::input_channel write_mouse_queue{write_mouse_queue_state, write_mouse_queue_event.view()};
    corehost::consoleapi::host_console_api write_mouse_api{
        buffer,      state,          write_mouse_queue, test_objects,
        test_window, test_processes, test_payload,      corehost::console::host_console_surface{}};
    corehost::coreio::io_msg write_mouse_message{};
    write_mouse_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
    write_mouse_message.descriptor.OutputSize = sizeof(write_mouse_message.body);
    auto *write_mouse_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(write_mouse_message.body);
    write_mouse_header->ApiNumber = ConsolepWriteConsoleInput;
    auto *write_mouse_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEINPUT_MSG *>(write_mouse_message.body + sizeof(CONSOLE_MSG_HEADER));
    write_mouse_request->Append = TRUE;
    write_mouse_request->NumRecords = 1;
    auto *write_mouse_record = reinterpret_cast<INPUT_RECORD *>(write_mouse_request + 1);
    write_mouse_record->EventType = MOUSE_EVENT;
    write_mouse_record->Event.MouseEvent.dwMousePosition = COORD{4, 2};
    write_mouse_record->Event.MouseEvent.dwButtonState = 1;
    write_mouse_api.handle(write_mouse_message);
    if (write_mouse_queue.record_count() != 1)
    {
        std::fprintf(stderr, "write mouse input failed\n");
        return EXIT_FAILURE;
    }
    corehost::consoleinput::input_event written_mouse{};
    (void)write_mouse_queue.read(std::span<corehost::consoleinput::input_event>{&written_mouse, 1});
    if (written_mouse.type() != corehost::consoleinput::input_event_type::mouse || written_mouse.mouse().x != 4)
    {
        std::fprintf(stderr, "write mouse input data failed\n");
        return EXIT_FAILURE;
    }

    add_alias_request->TargetLength = 1;
    add_alias_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_ADDALIAS_MSG) +
                                             sizeof(alias_exe) + sizeof(alias_source) + sizeof(alias_target);
    std::memcpy(alias_data, alias_exe, sizeof(alias_exe));
    std::memcpy(alias_data + 3, alias_source, sizeof(alias_source));
    std::memcpy(alias_data + 4, alias_target, sizeof(alias_target));
    api.handle(add_alias_message);

    corehost::coreio::io_msg filtered_length_message{};
    filtered_length_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASESLENGTH_MSG) + sizeof(alias_exe);
    filtered_length_message.descriptor.OutputSize = sizeof(filtered_length_message.body);
    auto *filtered_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(filtered_length_message.body);
    filtered_header->ApiNumber = ConsolepGetAliasesLength;
    auto *filtered_request =
        reinterpret_cast<CONSOLE_GETALIASESLENGTH_MSG *>(filtered_length_message.body + sizeof(CONSOLE_MSG_HEADER));
    filtered_request->Unicode = TRUE;
    std::memcpy(filtered_request + 1, alias_exe, sizeof(alias_exe));
    api.handle(filtered_length_message);
    if (filtered_request->AliasesLength != 8)
    {
        std::fprintf(stderr, "aliases length exe filter failed\n");
        return EXIT_FAILURE;
    }
    *reinterpret_cast<char16_t *>(filtered_request + 1) = u'X';
    api.handle(filtered_length_message);
    if (filtered_request->AliasesLength != 0)
    {
        std::fprintf(stderr, "aliases length unknown exe failed\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

static int run_console_api_pending_tests(console_api_fixture &fixture)
{
    auto &buffer = fixture.buffer;
    auto &state = fixture.state;
    auto &api = fixture.api;
    auto &input_queue = fixture.input_queue;
    auto &input_api = fixture.input_api;

    win32::event pending_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state pending_queue_state;
    corehost::consoleinput::input_channel pending_queue{pending_queue_state, pending_queue_event.view()};
    corehost::screen::screen_buffer pending_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state pending_state{4, 2};
    corehost::consoleapi::host_console_api pending_api{
        pending_buffer, pending_state,  pending_queue, test_objects,
        test_window,    test_processes, test_payload,  corehost::console::host_console_surface{}};
    corehost::coreio::io_msg pending_message{};
    pending_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    pending_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 3 * sizeof(char16_t);
    auto *pending_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(pending_message.body);
    pending_header->ApiNumber = ConsolepReadConsole;
    auto *pending_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(pending_message.body + sizeof(CONSOLE_MSG_HEADER));
    pending_request->Unicode = TRUE;
    pending_api.handle(pending_message);
    if (!pending_api.has_pending_read())
    {
        std::fprintf(stderr, "read console did not suspend\n");
        return EXIT_FAILURE;
    }
    pending_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    pending_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    pending_api.read_console(pending_message, false);
    if (pending_request->NumBytes != 3 * sizeof(char16_t))
    {
        std::fprintf(stderr, "read console resume failed\n");
        return EXIT_FAILURE;
    }

    // 一个进程的 cooked read 挂起时，另一个进程的 read 必须等待，不能复用或
    // 清掉前一个请求的行编辑状态。
    pending_state.input_mode = corehost::interop::win32::enable_line_input;
    corehost::coreio::io_msg cooked_a{};
    cooked_a.descriptor.Process = 42;
    cooked_a.descriptor.Identifier = LUID{1, 0};
    cooked_a.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    cooked_a.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 3 * sizeof(char16_t);
    auto *cooked_a_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cooked_a.body);
    cooked_a_header->ApiNumber = ConsolepReadConsole;
    auto *cooked_a_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cooked_a.body + sizeof(CONSOLE_MSG_HEADER));
    cooked_a_request->Unicode = TRUE;
    pending_api.handle(cooked_a);
    pending_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    pending_api.handle(cooked_a);
    if (!pending_api.has_pending_read())
    {
        std::fprintf(stderr, "first cooked read did not suspend\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg cooked_b{};
    cooked_b.descriptor.Process = 43;
    cooked_b.descriptor.Identifier = LUID{2, 0};
    cooked_b.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    cooked_b.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 3 * sizeof(char16_t);
    auto *cooked_b_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cooked_b.body);
    cooked_b_header->ApiNumber = ConsolepReadConsole;
    auto *cooked_b_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cooked_b.body + sizeof(CONSOLE_MSG_HEADER));
    cooked_b_request->Unicode = TRUE;
    pending_api.handle(cooked_b);
    if (!pending_api.has_pending_read())
    {
        std::fprintf(stderr, "second cooked read did not defer\n");
        return EXIT_FAILURE;
    }
    pending_api.terminate_read(cooked_b, corehost::consoleapi::pending_read_kind::console_read,
                               corehost::coreio::error::status_alerted);
    if (cooked_b.complete.IoStatus.Status != corehost::coreio::error::status_alerted || cooked_b_request->NumBytes != 0)
    {
        std::fprintf(stderr, "deferred cooked read termination failed\n");
        return EXIT_FAILURE;
    }

    pending_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    pending_api.handle(cooked_a);
    const auto *cooked_a_output = reinterpret_cast<const char16_t *>(cooked_a.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                     sizeof(CONSOLE_READCONSOLE_MSG));
    if (pending_api.has_pending_read() || cooked_a_request->NumBytes != 3 * sizeof(char16_t) ||
        cooked_a_output[0] != u'A' || cooked_a_output[1] != u'\r' || cooked_a_output[2] != u'\n')
    {
        std::fprintf(stderr, "cooked read editor was lost after another process terminated\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::io_msg ctrl_message{};
    ctrl_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_CTRLEVENT_MSG);
    ctrl_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_CTRLEVENT_MSG);
    auto *ctrl_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ctrl_message.body);
    ctrl_header->ApiNumber = ConsolepGenerateCtrlEvent;
    auto *ctrl_request = reinterpret_cast<CONSOLE_CTRLEVENT_MSG *>(ctrl_message.body + sizeof(CONSOLE_MSG_HEADER));
    ctrl_request->CtrlEvent = CTRL_C_EVENT;
    api.handle(ctrl_message);
    if (ctrl_message.complete.IoStatus.Status != 0)
    {
        std::fprintf(stderr, "generate ctrl event failed\n");
        return EXIT_FAILURE;
    }
    ctrl_request->CtrlEvent = 9;
    api.handle(ctrl_message);
    if (ctrl_message.complete.IoStatus.Status != corehost::coreio::error::status_invalid_parameter)
    {
        std::fprintf(stderr, "invalid ctrl event accepted\n");
        return EXIT_FAILURE;
    }

    win32::event flush_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state flush_queue_state;
    corehost::consoleinput::input_channel flush_queue{flush_queue_state, flush_queue_event.view()};
    corehost::screen::screen_buffer flush_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state flush_state{4, 2};
    corehost::consoleapi::host_console_api flush_api{
        flush_buffer, flush_state,    flush_queue,  test_objects,
        test_window,  test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg cancel_message{};
    cancel_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    cancel_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *cancel_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cancel_message.body);
    cancel_header->ApiNumber = ConsolepReadConsole;
    auto *cancel_read = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cancel_message.body + sizeof(CONSOLE_MSG_HEADER));
    cancel_read->Unicode = TRUE;
    flush_api.handle(cancel_message);
    if (!flush_api.has_pending_read())
    {
        std::fprintf(stderr, "flush pending read did not suspend\n");
        return EXIT_FAILURE;
    }
    corehost::coreio::io_msg flush_request{};
    flush_request.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER);
    auto *flush_request_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(flush_request.body);
    flush_request_header->ApiNumber = ConsolepFlushInputBuffer;
    flush_api.handle(flush_request);
    if (flush_request.complete.IoStatus.Status != 0)
    {
        std::fprintf(stderr, "flush failed\n");
        return EXIT_FAILURE;
    }

    win32::event input_wait_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state input_wait_queue_state;
    corehost::consoleinput::input_channel input_wait_queue{input_wait_queue_state, input_wait_queue_event.view()};
    corehost::screen::screen_buffer input_wait_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state input_wait_state{4, 2};
    corehost::consoleapi::host_console_api input_wait_api{
        input_wait_buffer, input_wait_state, input_wait_queue, test_objects,
        test_window,       test_processes,   test_payload,     corehost::console::host_console_surface{}};
    corehost::coreio::io_msg input_wait_message{};
    input_wait_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
    input_wait_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
    auto *input_wait_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(input_wait_message.body);
    input_wait_header->ApiNumber = ConsolepGetConsoleInput;
    auto *input_wait_request =
        reinterpret_cast<CONSOLE_GETCONSOLEINPUT_MSG *>(input_wait_message.body + sizeof(CONSOLE_MSG_HEADER));
    input_wait_request->Flags = 0;
    input_wait_api.handle(input_wait_message);
    if (input_wait_api.pending_kind() != corehost::consoleapi::pending_read_kind::console_input)
    {
        std::fprintf(stderr, "GetConsoleInput did not suspend\n");
        return EXIT_FAILURE;
    }
    input_wait_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    input_wait_api.read_console_input(input_wait_message, false);
    if (input_wait_request->NumRecords != 1)
    {
        std::fprintf(stderr, "GetConsoleInput resume failed\n");
        return EXIT_FAILURE;
    }

    win32::event peek_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state peek_queue_state;
    corehost::consoleinput::input_channel peek_queue{peek_queue_state, peek_queue_event.view()};
    peek_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    corehost::screen::screen_buffer peek_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state peek_state{4, 2};
    corehost::consoleapi::host_console_api peek_api{
        peek_buffer, peek_state,     peek_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg peek_message{};
    peek_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
    peek_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
    auto *peek_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(peek_message.body);
    peek_header->ApiNumber = ConsolepGetConsoleInput;
    auto *peek_request =
        reinterpret_cast<CONSOLE_GETCONSOLEINPUT_MSG *>(peek_message.body + sizeof(CONSOLE_MSG_HEADER));
    peek_request->Flags = CONSOLE_READ_NOREMOVE;
    peek_api.handle(peek_message);
    if (peek_request->NumRecords != 1 || peek_queue.record_count() != 1)
    {
        std::fprintf(stderr, "GetConsoleInput NOREMOVE failed\n");
        return EXIT_FAILURE;
    }

    win32::event edit_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state edit_queue_state;
    corehost::consoleinput::input_channel edit_queue{edit_queue_state, edit_queue_event.view()};
    corehost::screen::screen_buffer edit_buffer{corehost::interop::cell_extent{20, 4}};
    corehost::console::console_state edit_state{20, 4};
    corehost::consoleapi::host_console_api edit_api{
        edit_buffer, edit_state,     edit_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    edit_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    edit_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'B'}});
    corehost::consoleinput::key_event left_key;
    left_key.character = 0;
    left_key.key = corehost::consoleinput::virtual_key::left;
    edit_queue.push(corehost::consoleinput::input_event{left_key});
    edit_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'X'}});
    edit_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    corehost::coreio::io_msg edit_message{};
    edit_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    edit_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 16 * sizeof(char16_t);
    auto *edit_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(edit_message.body);
    edit_header->ApiNumber = ConsolepReadConsole;
    auto *edit_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(edit_message.body + sizeof(CONSOLE_MSG_HEADER));
    edit_request->Unicode = TRUE;
    edit_api.handle(edit_message);
    const auto *edit_output = reinterpret_cast<const char16_t *>(edit_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                 sizeof(CONSOLE_READCONSOLE_MSG));
    if (edit_request->NumBytes != 5 * sizeof(char16_t) || edit_output[0] != u'A' || edit_output[1] != u'X' ||
        edit_output[2] != u'B')
    {
        std::fprintf(stderr, "line editing failed\n");
        return EXIT_FAILURE;
    }

    edit_queue.push(corehost::consoleinput::input_event{left_key});
    corehost::consoleinput::key_event up_key;
    up_key.character = 0;
    up_key.key = corehost::consoleinput::virtual_key::up;
    edit_queue.push(corehost::consoleinput::input_event{up_key});
    edit_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    edit_api.handle(edit_message);
    if (edit_request->NumBytes != 5 * sizeof(char16_t) || edit_output[0] != u'A' || edit_output[1] != u'X' ||
        edit_output[2] != u'B')
    {
        std::fprintf(stderr, "history recall failed\n");
        return EXIT_FAILURE;
    }

    win32::event prepend_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state prepend_queue_state;
    corehost::consoleinput::input_channel prepend_queue{prepend_queue_state, prepend_queue_event.view()};
    prepend_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'C'}});
    corehost::screen::screen_buffer prepend_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state prepend_state{4, 2};
    corehost::consoleapi::host_console_api prepend_api{
        prepend_buffer, prepend_state,  prepend_queue, test_objects,
        test_window,    test_processes, test_payload,  corehost::console::host_console_surface{}};
    corehost::coreio::io_msg prepend_message{};
    prepend_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEINPUT_MSG) + 2 * sizeof(INPUT_RECORD);
    prepend_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEINPUT_MSG);
    auto *prepend_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(prepend_message.body);
    prepend_header->ApiNumber = ConsolepWriteConsoleInput;
    auto *prepend_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEINPUT_MSG *>(prepend_message.body + sizeof(CONSOLE_MSG_HEADER));
    prepend_request->NumRecords = 2;
    auto *prepend_records = reinterpret_cast<INPUT_RECORD *>(prepend_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                             sizeof(CONSOLE_WRITECONSOLEINPUT_MSG));
    prepend_records[0].EventType = KEY_EVENT;
    prepend_records[0].Event.KeyEvent.bKeyDown = TRUE;
    prepend_records[0].Event.KeyEvent.uChar.UnicodeChar = u'A';
    prepend_records[1].EventType = KEY_EVENT;
    prepend_records[1].Event.KeyEvent.bKeyDown = TRUE;
    prepend_records[1].Event.KeyEvent.uChar.UnicodeChar = u'B';
    prepend_api.handle(prepend_message);
    std::array<corehost::consoleinput::input_event, 3> prepend_events{};
    const auto prepend_count = prepend_queue.read(std::span<corehost::consoleinput::input_event>{prepend_events});
    if (prepend_count != 3 || prepend_events[0].key().character != u'A' || prepend_events[1].key().character != u'B' ||
        prepend_events[2].key().character != u'C')
    {
        std::fprintf(stderr, "WriteConsoleInput prepend order failed\n");
        return EXIT_FAILURE;
    }

    win32::event partial_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state partial_queue_state;
    corehost::consoleinput::input_channel partial_queue{partial_queue_state, partial_queue_event.view()};
    corehost::screen::screen_buffer partial_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state partial_state{8, 2};
    corehost::consoleapi::host_console_api partial_api{
        partial_buffer, partial_state,  partial_queue, test_objects,
        test_window,    test_processes, test_payload,  corehost::console::host_console_surface{}};
    partial_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    corehost::coreio::io_msg partial_message{};
    partial_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    partial_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8 * sizeof(char16_t);
    auto *partial_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(partial_message.body);
    partial_header->ApiNumber = ConsolepReadConsole;
    auto *partial_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(partial_message.body + sizeof(CONSOLE_MSG_HEADER));
    partial_request->Unicode = TRUE;
    partial_api.handle(partial_message);
    if (partial_api.pending_kind() != corehost::consoleapi::pending_read_kind::console_read)
    {
        std::fprintf(stderr, "partial line did not suspend\n");
        return EXIT_FAILURE;
    }
    partial_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    partial_api.read_console(partial_message, false);
    if (partial_request->NumBytes != 3 * sizeof(char16_t))
    {
        std::fprintf(stderr, "partial line resume failed\n");
        return EXIT_FAILURE;
    }
    const auto *partial_data = reinterpret_cast<const char16_t *>(partial_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                  sizeof(CONSOLE_READCONSOLE_MSG));
    if (partial_data[0] != u'A' || partial_data[1] != u'\r')
    {
        std::fprintf(stderr, "partial line data failed\n");
        return EXIT_FAILURE;
    }

    win32::event ansi_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state ansi_queue_state;
    corehost::consoleinput::input_channel ansi_queue{ansi_queue_state, ansi_queue_event.view()};
    ansi_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'A'}});
    ansi_queue.push(corehost::consoleinput::input_event{corehost::consoleinput::key_event{u'\r'}});
    corehost::screen::screen_buffer ansi_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state ansi_state{8, 2};
    corehost::consoleapi::host_console_api ansi_api{
        ansi_buffer, ansi_state,     ansi_queue,   test_objects,
        test_window, test_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg ansi_message{};
    ansi_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    ansi_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 8;
    auto *ansi_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ansi_message.body);
    ansi_header->ApiNumber = ConsolepReadConsole;
    auto *ansi_request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(ansi_message.body + sizeof(CONSOLE_MSG_HEADER));
    ansi_request->Unicode = FALSE;
    ansi_api.handle(ansi_message);
    if (ansi_request->NumBytes != 3)
    {
        std::fprintf(stderr, "ansi read console failed bytes=%lu unicode=%d\\n", ansi_request->NumBytes,
                     ansi_request->Unicode);
        return EXIT_FAILURE;
    }
    const auto *ansi_data = reinterpret_cast<const char *>(ansi_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                           sizeof(CONSOLE_READCONSOLE_MSG));
    if (ansi_data[0] != 'A' || ansi_data[1] != '\r' || ansi_data[2] != '\n')
    {
        std::fprintf(stderr, "ansi read console data failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer ansi_write_buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state ansi_write_state{8, 2};
    ansi_write_state.input_code_page = 65001;
    corehost::consoleapi::host_console_api ansi_write_api{
        ansi_write_buffer, ansi_write_state, test_input,   test_objects,
        test_window,       test_processes,   test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg ansi_write_message{};
    ansi_write_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG) + 2;
    ansi_write_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLE_MSG);
    auto *ansi_write_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ansi_write_message.body);
    ansi_write_header->ApiNumber = ConsolepWriteConsole;
    auto *ansi_write_request =
        reinterpret_cast<CONSOLE_WRITECONSOLE_MSG *>(ansi_write_message.body + sizeof(CONSOLE_MSG_HEADER));
    ansi_write_request->Unicode = FALSE;
    auto *ansi_write_data = reinterpret_cast<char *>(ansi_write_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                     sizeof(CONSOLE_WRITECONSOLE_MSG));
    ansi_write_data[0] = 'O';
    ansi_write_data[1] = 'K';
    ansi_write_api.handle(ansi_write_message);
    if (ansi_write_buffer.at(0, 0).primary() != u'O' || ansi_write_buffer.at(1, 0).primary() != u'K')
    {
        std::fprintf(stderr, "ansi write console failed\n");
        return EXIT_FAILURE;
    }

    (void)ansi_write_buffer.write_scalar(0, 1, u'A', corehost::screen::cell_style{});
    (void)ansi_write_buffer.write_scalar(1, 1, u'B', corehost::screen::cell_style{});
    corehost::coreio::io_msg ansi_read_message{};
    ansi_read_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG);
    ansi_read_message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG) + 4;
    auto *ansi_read_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ansi_read_message.body);
    ansi_read_header->ApiNumber = ConsolepReadConsoleOutputString;
    auto *ansi_read_request =
        reinterpret_cast<CONSOLE_READCONSOLEOUTPUTSTRING_MSG *>(ansi_read_message.body + sizeof(CONSOLE_MSG_HEADER));
    ansi_read_request->ReadCoord = COORD{0, 1};
    ansi_read_request->NumRecords = 2;
    ansi_read_request->StringType = CONSOLE_ASCII;
    ansi_write_api.handle(ansi_read_message);
    if (ansi_read_request->NumRecords != 2)
    {
        std::fprintf(stderr, "ansi read output string failed\n");
        return EXIT_FAILURE;
    }
    const auto *ansi_read_data = reinterpret_cast<const char *>(ansi_read_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                                sizeof(CONSOLE_READCONSOLEOUTPUTSTRING_MSG));
    if (ansi_read_data[0] != 'A' || ansi_read_data[1] != 'B')
    {
        std::fprintf(stderr, "ansi read output data failed\n");
        return EXIT_FAILURE;
    }

    win32::event ansi_input_queue_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state ansi_input_queue_state;
    corehost::consoleinput::input_channel ansi_input_queue{ansi_input_queue_state, ansi_input_queue_event.view()};
    corehost::consoleapi::host_console_api ansi_input_api{
        ansi_write_buffer, ansi_write_state, ansi_input_queue, test_objects,
        test_window,       test_processes,   test_payload,     corehost::console::host_console_surface{}};
    corehost::coreio::io_msg ansi_input_message{};
    ansi_input_message.descriptor.InputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEINPUT_MSG) + sizeof(INPUT_RECORD);
    ansi_input_message.descriptor.OutputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEINPUT_MSG);
    auto *ansi_input_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ansi_input_message.body);
    ansi_input_header->ApiNumber = ConsolepWriteConsoleInput;
    auto *ansi_input_request =
        reinterpret_cast<CONSOLE_WRITECONSOLEINPUT_MSG *>(ansi_input_message.body + sizeof(CONSOLE_MSG_HEADER));
    ansi_input_request->NumRecords = 1;
    ansi_input_request->Unicode = FALSE;
    auto *ansi_input_record = reinterpret_cast<INPUT_RECORD *>(ansi_input_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                               sizeof(CONSOLE_WRITECONSOLEINPUT_MSG));
    ansi_input_record->EventType = KEY_EVENT;
    ansi_input_record->Event.KeyEvent.bKeyDown = TRUE;
    ansi_input_record->Event.KeyEvent.uChar.AsciiChar = 'Z';
    ansi_input_api.handle(ansi_input_message);
    corehost::consoleinput::input_event ansi_event{};
    if (ansi_input_queue.read(std::span<corehost::consoleinput::input_event>{&ansi_event, 1}) != 1 ||
        ansi_event.key().character != u'Z')
    {
        std::fprintf(stderr, "ansi write input data failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::process_registry ctrl_processes;
    ctrl_processes.add(42, 7);
    corehost::screen::screen_buffer ctrl_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state ctrl_state{4, 2};
    win32::event ctrl_input_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state ctrl_input_state;
    corehost::consoleinput::input_channel ctrl_input{ctrl_input_state, ctrl_input_event.view()};
    corehost::consoleapi::host_console_api ctrl_api{
        ctrl_buffer, ctrl_state,     ctrl_input,   test_objects,
        test_window, ctrl_processes, test_payload, corehost::console::host_console_surface{}};
    corehost::coreio::io_msg ctrl_group_message{};
    ctrl_group_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_CTRLEVENT_MSG);
    auto *ctrl_group_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(ctrl_group_message.body);
    ctrl_group_header->ApiNumber = ConsolepGenerateCtrlEvent;
    auto *ctrl_group_request =
        reinterpret_cast<CONSOLE_CTRLEVENT_MSG *>(ctrl_group_message.body + sizeof(CONSOLE_MSG_HEADER));
    ctrl_group_request->CtrlEvent = CTRL_C_EVENT;
    ctrl_group_request->ProcessGroupId = 7;
    ctrl_api.handle(ctrl_group_message);
    const auto ctrl_events = ctrl_api.collect_ctrl_events();
    if (ctrl_events.size() != 1 || ctrl_events[0].first != CTRL_C_EVENT || ctrl_events[0].second != 42)
    {
        std::fprintf(stderr, "ctrl target failed\n");
        return EXIT_FAILURE;
    }

    corehost::consoleinput::key_event ctrl_c_key{};
    ctrl_c_key.key = static_cast<corehost::consoleinput::virtual_key>('C');
    ctrl_c_key.control_state = 0x0008; // LEFT_CTRL_PRESSED
    ctrl_c_key.key_down = true;
    if (!ctrl_api.handle_control_key(ctrl_c_key))
    {
        std::fprintf(stderr, "ctrl+c key was not consumed\n");
        return EXIT_FAILURE;
    }
    const auto ctrl_termination = ctrl_api.take_input_termination();
    if (ctrl_termination != corehost::consoleapi::read_termination::ctrl_c)
    {
        std::fprintf(stderr, "ctrl+c read termination was not recorded\n");
        return EXIT_FAILURE;
    }
    const auto input_ctrl_events = ctrl_api.collect_ctrl_events();
    if (input_ctrl_events.size() != 1 || input_ctrl_events[0].first != CTRL_C_EVENT ||
        input_ctrl_events[0].second != 42)
    {
        std::fprintf(stderr, "input ctrl target failed\n");
        return EXIT_FAILURE;
    }

    // 同一事务内同时记录 Ctrl+C 和 Ctrl+Break 时，两个事件都必须交付。
    if (!ctrl_api.handle_control_key(ctrl_c_key))
    {
        std::fprintf(stderr, "second ctrl+c key was not consumed\n");
        return EXIT_FAILURE;
    }
    corehost::consoleinput::key_event ctrl_break_key{};
    ctrl_break_key.key = static_cast<corehost::consoleinput::virtual_key>(VK_CANCEL);
    ctrl_break_key.control_state = 0x0008;
    ctrl_break_key.key_down = true;
    if (!ctrl_api.handle_control_key(ctrl_break_key))
    {
        std::fprintf(stderr, "ctrl+break key was not consumed\n");
        return EXIT_FAILURE;
    }
    const auto combined_events = ctrl_api.collect_ctrl_events();
    if (combined_events.size() != 2 || combined_events[0].first != CTRL_C_EVENT || combined_events[0].second != 42 ||
        combined_events[1].first != CTRL_BREAK_EVENT || combined_events[1].second != 42)
    {
        std::fprintf(stderr, "combined ctrl flags must deliver both events\n");
        return EXIT_FAILURE;
    }
    if (!ctrl_api.collect_ctrl_events().empty())
    {
        std::fprintf(stderr, "combined ctrl flags must be consumed\n");
        return EXIT_FAILURE;
    }

    // 首个客户端尚未连接时产生的控制事件没有目标，不能在以后连接的新进程上重放。
    ctrl_processes.clear();
    if (!ctrl_api.handle_control_key(ctrl_c_key) || !ctrl_api.collect_ctrl_events().empty())
    {
        std::fprintf(stderr, "targetless ctrl event was not consumed\n");
        return EXIT_FAILURE;
    }
    ctrl_processes.add(42, 7);
    if (!ctrl_api.collect_ctrl_events().empty())
    {
        std::fprintf(stderr, "targetless ctrl event was replayed to a later process\n");
        return EXIT_FAILURE;
    }

    std::printf("libconsole API tests passed\n");
    return EXIT_SUCCESS;

    return EXIT_SUCCESS;
}

// Tab 走到下一个制表位：输入 ab<TAB>cd<CR> 后，读到的文本应为 ab + 6 个空格 + cd。
static int run_console_api_input_tests(console_api_fixture &fixture)
{
    corehost::coreio::io_msg message{};
    message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + 32 * sizeof(char16_t);

    auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
    header->ApiNumber = ConsolepReadConsole;
    auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
    request->Unicode = TRUE;

    constexpr std::u16string_view typed{u"ab\tcd\r"};
    for (const auto character : typed)
    {
        fixture.input_queue.push(corehost::consoleinput::input_event{
            corehost::consoleinput::key_event{character},
        });
    }

    fixture.input_api.handle(message);

    const auto *data =
        reinterpret_cast<const char16_t *>(message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG));
    const auto units = request->NumBytes / sizeof(char16_t);
    if (units != 12)
    {
        std::fprintf(stderr, "tab stop: expected 12 units, got %zu\n", units);
        return EXIT_FAILURE;
    }

    for (std::size_t i = 2; i < 8; ++i)
    {
        if (data[i] != u' ')
        {
            std::fprintf(stderr, "tab stop: unit %zu is %04x, expected space\n", i, static_cast<unsigned>(data[i]));
            return EXIT_FAILURE;
        }
    }

    if (data[0] != u'a' || data[1] != u'b' || data[8] != u'c' || data[9] != u'd')
    {
        std::fprintf(stderr, "tab stop: text mismatch\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
static int run_console_api_vt52_tests(console_api_fixture &fixture)
{
    auto &buffer = fixture.buffer;
    auto &state = fixture.state;
    state.output_mode = corehost::interop::win32::enable_virtual_terminal_processing;
    buffer.set_cursor_position(2, 1);

    // DECANM reset switches the local output parser to VT52. ESC A must then
    // act as cursor-up rather than as an ANSI Alt+A character sequence.
    write_console_vt(fixture, u"\x1b[?2l\x1b"
                              "A");
    if (state.private_mode_enabled(corehost::console::private_mode::ansi))
    {
        std::fprintf(stderr, "console API: DECANM reset did not clear ANSI mode\n");
        return EXIT_FAILURE;
    }
    if (buffer.cursor_x() != 2 || buffer.cursor_y() != 0)
    {
        std::fprintf(stderr, "console API: VT52 ESC A did not move the cursor\n");
        return EXIT_FAILURE;
    }

    // VT52 direct cursor address to row 1, column 4.
    write_console_vt(fixture, u"\x1bY #");
    if (buffer.cursor_x() != 3 || buffer.cursor_y() != 0)
    {
        std::fprintf(stderr, "console API: VT52 direct cursor address failed\n");
        return EXIT_FAILURE;
    }

    // ESC < exits VT52. CSI B must parse as ANSI after that.
    write_console_vt(fixture, u"\x1b<");
    if (!state.private_mode_enabled(corehost::console::private_mode::ansi))
    {
        std::fprintf(stderr, "console API: VT52 ESC < did not restore ANSI mode\n");
        return EXIT_FAILURE;
    }
    write_console_vt(fixture, u"\x1b[B");
    if (buffer.cursor_y() != 1)
    {
        std::fprintf(stderr, "console API: ANSI CSI B after VT52 failed\n");
        return EXIT_FAILURE;
    }

    state.line_drawing_charset = true;
    write_console_vt(fixture, u"\x1b[?2h");
    if (state.line_drawing_charset)
    {
        std::fprintf(stderr, "console API: DECANM did not soft-reset the charset\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

int main()
{
    console_api_fixture fixture;
    int result = EXIT_SUCCESS;
    result = run_console_api_output_tests(fixture);
    if (result != EXIT_SUCCESS)
        return result;

    result = run_console_api_display_tests(fixture);
    if (result != EXIT_SUCCESS)
        return result;

    result = run_console_api_pending_tests(fixture);
    if (result != EXIT_SUCCESS)
        return result;

    console_api_fixture input_fixture;
    result = run_console_api_input_tests(input_fixture);
    if (result != EXIT_SUCCESS)
        return result;

    console_api_fixture vt52_fixture;
    result = run_console_api_vt52_tests(vt52_fixture);
    if (result != EXIT_SUCCESS)
        return result;

    return result;
}

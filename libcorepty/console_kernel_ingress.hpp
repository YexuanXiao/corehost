#pragma once

#include "libconsole/console_api.hpp"
#include "libconsole/console_context.hpp"
#include "libconsole/input_focus.hpp"
#include "libconsole/key_input.hpp"
#include "libconsole/key_map.hpp"

#include "libvtstate/apply.hpp"
#include "libvtparser/vt_parser.hpp"
#include "libvtstate/vtstate.hpp"
#include "libvtstate/terminal_response.hpp"

#include <cstddef>
#include <span>
#include <cstdint>
#include <string_view>

namespace corehost::console
{

// Kernel-side ingress for decoded ConPTY input. It owns the separate input and
// output VT parser states that used to live in corepty::session, but never
// touches HWND, pty handles, terminal_writer, or the old session.
template <typename Surface = console::host_console_surface>
class console_kernel_ingress
{
  public:
    console_kernel_ingress(console_context &context, consoleapi::console_api<Surface> &api,
                           Surface surface = {}) noexcept
        : context_{context}, api_{api}, surface_{std::move(surface)}, input_parser_{input_raw_},
          output_parser_{output_raw_}
    {
    }

    console_kernel_ingress(const console_kernel_ingress &) = delete;
    console_kernel_ingress &operator=(const console_kernel_ingress &) = delete;

    void feed_input(std::u16string_view input)
    {
        const auto original = input;
        while (!input.empty())
        {
            const auto offset = original.size() - input.size();
            const auto result = input_parser_.parse(input);
            input.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                break;
            }

            // The parser splits ground text into homogeneous ASCII / non-ASCII
            // blocks. Both are the same thing to the input queue, so consecutive
            // blocks are merged into one text event. The merged run is contiguous
            // in the current feed_input input, so keep only its offset/length and
            // copy the characters once when the event is emitted.
            if (result.id == vtparser::vt_message_id::continue_text || result.id == vtparser::vt_message_id::text_ascii)
            {
                if (pending_text_size_ == 0)
                {
                    pending_text_offset_ = offset;
                }
                pending_text_size_ += result.message.payload.text.size();
                input_parser_.reset();
                continue;
            }

            flush_pending_text(original);
            consume(result);
            input_parser_.reset();
        }

        flush_pending_text(original);
    }

    // 返回 true 表示本次请求已同步完成；false 表示已挂起，等待 pending_api()。
    [[nodiscard]] bool handle_api(coreio::io_msg &message)
    {
        api_.handle(message);
        return !api_.has_pending_read();
    }

    [[nodiscard]] bool pending_api() const noexcept
    {
        return api_.has_pending_read();
    }

    [[nodiscard]] bool cancel_api(coreio::io_msg &message) noexcept
    {
        api_.cancel_cooked_read(message);
        return !api_.has_pending_read();
    }

    std::size_t write_raw(std::span<const char> bytes)
    {
        if (bytes.empty())
        {
            return 0;
        }

        const auto code_page = context_.state().output_code_page;
        text_.resize(bytes.size());
        const auto units =
            ::MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()),
                                  reinterpret_cast<LPWSTR>(text_.data()), static_cast<int>(text_.size()));
        if (units <= 0)
        {
            text_.clear();
            return 0;
        }
        text_.resize(static_cast<std::size_t>(units));

        auto input = std::u16string_view{text_};
        while (!input.empty())
        {
            sync_parser_mode();
            const auto result = output_parser_.parse(input);
            input.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                break;
            }
            surface_.forward_application_vt(result);
            if (console::handle_terminal_query(surface_, result, context_.state(), context_.screen(),
                                               context_.input()))
            {
                output_parser_.reset();
                continue;
            }
            if ((result.id == vtparser::vt_message_id::apc_sequence ||
                 result.id == vtparser::vt_message_id::dcs_sequence) &&
                applier_.apply_image(result.raw_sequence, context_.screen(), context_.state()))
            {
                output_parser_.reset();
                continue;
            }
            (void)vtstate::apply(result.id, result.message, context_.screen(), context_.state(), applier_);
            output_parser_.reset();
        }
        return units;
    }

    void apply_resize(std::uint16_t width, std::uint16_t height)
    {
        if (width == 0 || height == 0)
        {
            return;
        }

        auto &screen = context_.screen();
        auto &state = context_.state();
        state.resize(width, height);
        screen.resize(interop::cell_extent{width, height}, state.default_style);
        screen.set_viewport(interop::cell_rect{0, 0, interop::to_column_count(width), interop::to_row_count(height)});
    }

    void clear()
    {
        // 清屏属于 kernel 自身能力（§10.3），这里只做转发，避免两份实现。
        context_.clear_screen();
    }

  private:
    // Pushes the accumulated text blocks as one input event. feed_input merges
    // consecutive continue_text / text_ascii messages here so the parser's block
    // split never reaches the console input queue as extra event boundaries.
    void flush_pending_text(std::u16string_view original)
    {
        if (pending_text_size_ == 0)
        {
            return;
        }

        context_.input().push(consoleinput::input_event{
            utility::raw_u16string{original.substr(pending_text_offset_, pending_text_size_)}});
        pending_text_offset_ = 0;
        pending_text_size_ = 0;
    }

    [[nodiscard]] static std::u16string_view vt_input_sequence(consoleinput::virtual_key key) noexcept
    {
        switch (key)
        {
        case consoleinput::virtual_key::f1:
            return u"\x1bOP";
        case consoleinput::virtual_key::f2:
            return u"\x1bOQ";
        case consoleinput::virtual_key::f3:
            return u"\x1bOR";
        case consoleinput::virtual_key::f4:
            return u"\x1bOS";
        case consoleinput::virtual_key::f5:
            return u"\x1b[15~";
        case consoleinput::virtual_key::f6:
            return u"\x1b[17~";
        case consoleinput::virtual_key::f7:
            return u"\x1b[18~";
        case consoleinput::virtual_key::f8:
            return u"\x1b[19~";
        case consoleinput::virtual_key::f9:
            return u"\x1b[20~";
        case consoleinput::virtual_key::f10:
            return u"\x1b[21~";
        case consoleinput::virtual_key::f11:
            return u"\x1b[23~";
        case consoleinput::virtual_key::f12:
            return u"\x1b[24~";
        case consoleinput::virtual_key::up:
            return u"\x1b[A";
        case consoleinput::virtual_key::down:
            return u"\x1b[B";
        case consoleinput::virtual_key::right:
            return u"\x1b[C";
        case consoleinput::virtual_key::left:
            return u"\x1b[D";
        case consoleinput::virtual_key::home:
            return u"\x1b[H";
        case consoleinput::virtual_key::end:
            return u"\x1b[F";
        case consoleinput::virtual_key::insert:
            return u"\x1b[2~";
        case consoleinput::virtual_key::del:
            return u"\x1b[3~";
        case consoleinput::virtual_key::page_up:
            return u"\x1b[5~";
        case consoleinput::virtual_key::page_down:
            return u"\x1b[6~";
        default:
            return {};
        }
    }

    [[nodiscard]] static bool is_terminal_response(vtparser::vt_message_id id) noexcept
    {
        switch (id)
        {
        case vtparser::vt_message_id::device_attributes:
        case vtparser::vt_message_id::cpr_response:
        case vtparser::vt_message_id::set_palette_color:
        case vtparser::vt_message_id::set_window_title:
            return true;
        default:
            return false;
        }
    }

    void push_key(consoleinput::key_event key)
    {
        context_.input().push(consoleinput::input_event{key});
    }

    // The modifier parameter lives in count.modifier for relative cursor moves and
    // in position.modifier for the Home/End spellings; pick whichever the message
    // carries.
    [[nodiscard]] static short modifier_of(const vtparser::vt_parse_result &result) noexcept
    {
        if (result.id == vtparser::vt_message_id::cursor_position)
        {
            return result.message.payload.position.modifier;
        }
        return result.message.payload.count.modifier;
    }

    // 从序列的修饰键参数算出 dwControlKeyState：参数值是 1 + (SHIFT | ALT | CTRL)，
    // 减 1 后按位取修饰键。键簇（方向键、Home/End、INS/DEL/PGUP/PGDN）额外置
    // ENHANCED_KEY；没有写修饰键参数的序列按 0 处理。
    [[nodiscard]] static std::uint32_t arrow_control_state(short modifier, bool enhanced) noexcept
    {
        const int vt_modifiers = modifier > 0 ? modifier - 1 : 0;
        std::uint32_t state = enhanced ? 0x0100u : 0u;
        if ((vt_modifiers & 1) != 0)
        {
            state |= 0x0010u; // SHIFT_PRESSED
        }
        if ((vt_modifiers & 2) != 0)
        {
            state |= 0x0002u; // LEFT_ALT_PRESSED
        }
        if ((vt_modifiers & 4) != 0)
        {
            state |= 0x0008u; // LEFT_CTRL_PRESSED
        }
        return state;
    }

    void sync_parser_mode() noexcept
    {
        output_parser_.set_ansi_mode(context_.state().private_mode_enabled(private_mode::ansi));
    }

    void consume(const vtparser::vt_parse_result &result)
    {
        auto &input = context_.input();
        auto &screen = context_.screen();
        auto &state = context_.state();

        // Key messages are converted at most once per parse result.
        const auto key = consoleinput::key_from_message(result.id, result.message);

        if (result.id == vtparser::vt_message_id::win32_input_key)
        {
            // key_from_message always builds a key for win32_input_key, so the
            // optional is a precondition rather than a runtime case.
            assert(key.has_value());
            // 按 Ctrl 且未按 Alt 时：Ctrl+C 在 ENABLE_PROCESSED_INPUT 下发 CTRL_C_EVENT，
            // Ctrl+Break 发 CTRL_BREAK_EVENT，两者都只在下行时触发并连同上行一起丢弃；
            // Ctrl+Esc 和 Alt+Esc 直接丢弃。
            if ((key->control_state & 0x0008) != 0 && (key->control_state & 0x0002) == 0)
            {
                const auto vk = std::to_underlying(key->key);
                if (vk == 'C' && (state.input_mode & 0x0001) != 0)
                {
                    if (key->key_down)
                    {
                        api_.raise_ctrl_event(0); // CTRL_C_EVENT
                    }
                    return;
                }
                if (vk == 0x03) // VK_CANCEL, Ctrl+Break
                {
                    if (key->key_down)
                    {
                        api_.raise_ctrl_event(1); // CTRL_BREAK_EVENT
                    }
                    return;
                }
                if (vk == 0x1B) // VK_ESCAPE, Ctrl+Esc
                {
                    return;
                }
            }
            if ((key->control_state & 0x0002) != 0 && std::to_underlying(key->key) == 0x1B)
            {
                return; // Alt+Esc
            }
            if ((state.input_mode & 0x0200) != 0)
            {
                // The outer terminal keeps sending Win32 input even after the
                // application disables 9001. Re-encode the parsed key event
                // through the same local keyboard codec as host input, which
                // produces a canonical Win32 sequence when 9001 is enabled and
                // ordinary VT input text when it is disabled.
                key_input_event input_key;
                input_key.virtual_key = static_cast<std::uint16_t>(std::to_underlying(key->key));
                input_key.scan_code = static_cast<std::uint16_t>(key->scan_code & 0x00FFu);
                input_key.character = key->character;
                input_key.control_state = key->control_state;
                input_key.repeat_count = key->repeat_count;
                input_key.key_down = key->key_down;
                const bool local_win32 = state.private_mode_enabled(private_mode::win32_input);
                if (!local_win32)
                {
                    if (input_key.key_down)
                    {
                        input_key.key_repeat = has_last_win32_virtual_key_ &&
                                               last_win32_virtual_key_ == input_key.virtual_key;
                        has_last_win32_virtual_key_ = true;
                        last_win32_virtual_key_ = input_key.virtual_key;
                    }
                    else
                    {
                        has_last_win32_virtual_key_ = false;
                    }
                }
                utility::raw_u16string sequence;
                if (try_encode_host_key(state, input_key, sequence))
                {
                    if (!sequence.empty())
                    {
                        input.push(consoleinput::input_event{std::move(sequence)});
                    }
                    return;
                }
                if (input_key.key_down)
                {
                    const bool alt = key_alt(input_key.control_state);
                    const bool control = key_control(input_key.control_state);
                    const bool shift = key_shift(input_key.control_state);
                    const auto key_code = input_key.virtual_key;
                    if (input_key.character != 0)
                    {
                        if (control)
                        {
                            input_key.character = control_character(input_key.character);
                        }
                        if (alt && state.private_mode_enabled(private_mode::ansi))
                        {
                            sequence.push_back(u'\x1b');
                        }
                        sequence.push_back(input_key.character);
                    }
                    else if (alt && !control && key_code >= u'A' && key_code <= u'Z')
                    {
                        if (state.private_mode_enabled(private_mode::ansi))
                        {
                            sequence.push_back(u'\x1b');
                        }
                        sequence.push_back(static_cast<char16_t>(shift ? key_code : key_code - u'A' + u'a'));
                    }
                    else if (control && !alt && key_code >= u'A' && key_code <= u'Z')
                    {
                        sequence.push_back(control_character(static_cast<char16_t>(key_code)));
                    }
                    if (!sequence.empty())
                    {
                        input.push(consoleinput::input_event{std::move(sequence)});
                    }
                }
                return;
            }
            if (key->character == 0 && screen.alternate_active())
            {
                if (key->key_down)
                {
                    for (const auto ch : vt_input_sequence(key->key))
                    {
                        input.push(consoleinput::input_event{consoleinput::key_from_character(ch, true)});
                    }
                }
                return;
            }
            input.push(consoleinput::input_event{*key});
            return;
        }

        if (is_terminal_response(result.id))
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }

        // 解析器已经把 `CSI I` / `CSI O` 识别成焦点序列（无参数形式）；
        // 输出方向对同一个 id 另有含义（CHT / 无动作），由 apply 处理。
        // 焦点输入和主机窗口焦点必须共用同一投递规则。
        if (result.id == vtparser::vt_message_id::focus_in)
        {
            consoleinput::push_focus_input(input, state, true, result.raw_sequence);
            return;
        }

        if (result.id == vtparser::vt_message_id::focus_out)
        {
            consoleinput::push_focus_input(input, state, false, result.raw_sequence);
            return;
        }

        // `ESC <char>`：开了 ENABLE_VIRTUAL_TERMINAL_INPUT 就原样交回，否则转成
        // 带 Alt 的按键。字符由 payload 携带，不需要再看 raw_sequence。
        if (result.id == vtparser::vt_message_id::esc_character)
        {
            if ((state.input_mode & 0x0200) != 0)
            {
                input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
                return;
            }

            const auto ch = static_cast<char16_t>(result.message.payload.count.value);
            // ESC 后跟 C0 时保留控制字符自身的 Ctrl 并加 Alt；其余只加 Alt。
            const std::uint32_t alt = (ch < 0x20 || ch == 0x7F) ? (0x0008u | 0x0002u) : 0x0002u;
            push_key(consoleinput::key_event{.character = ch,
                                             .key = static_cast<consoleinput::virtual_key>(0),
                                             .control_state = alt,
                                             .key_down = true});
            return;
        }

        // 输入方向处理不了的序列原样交回应用，且不受 ENABLE_VIRTUAL_TERMINAL_INPUT
        // 影响。解析器把未识别序列报成 unknown_sequence；cursor_next_line 和
        // cursor_horiz_absolute 只有输出方向有含义，输入方向同样交回。
        //
        // VT 输入模式下，终端发来的已识别控制序列也必须原样交给应用；只有
        // Win32 Input Mode、焦点事件和响应文本由本端按专用协议处理。conhost
        // 的输入状态机同样在 VT 输入模式下让普通键序列透传。
        if ((state.input_mode & 0x0200) != 0 && !result.raw_sequence.empty())
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }
        //
        // 整段作为一个 text 事件入队：read() 在队列边界把它展开成逐单元的 down/up 对，
        // 消费方看到的记录与逐字符入队完全一致，而队列只存一个事件、只唤醒一次。
        // 原样入队也意味着不经过键盘映射重新编码。
        if (result.id == vtparser::vt_message_id::unknown_sequence ||
            result.id == vtparser::vt_message_id::cursor_next_line ||
            result.id == vtparser::vt_message_id::cursor_horiz_absolute)
        {
            assert(!result.raw_sequence.empty());
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }

        // Mouse input encoding is carried by the sequence itself. In VT input
        // mode the raw sequence belongs to the application; otherwise it is
        // converted to a Win32 MOUSE_EVENT. Private tracking state controls what
        // the terminal sends, not how a received sequence is delivered.
        std::uint32_t buttons = context_.input().mouse_buttons();
        const auto mouse = consoleinput::mouse_from_message(result.id, result.message, &buttons);
        if (mouse.has_value())
        {
            context_.input().set_mouse_buttons(buttons);
            input.push(consoleinput::input_event{*mouse});
            return;
        }

        // 同一个序列在两个方向含义不同，由消费方决定它在当前方向上的语义。
        // 这里是输入消费方，按输入方向读这些 id；apply() 保留输出方向的含义。
        //
        // dwControlKeyState 由序列的修饰键参数算出；键簇（方向键、Home/End、
        // INS/DEL/PGUP/PGDN）额外置 ENHANCED_KEY，F1-F12 不置。
        consoleinput::virtual_key arrow_key{};
        bool has_arrow = false;
        bool enhanced = false;
        switch (result.id)
        {
        case vtparser::vt_message_id::cursor_up:
            arrow_key = consoleinput::virtual_key::up;
            has_arrow = true;
            enhanced = true;
            break;
        case vtparser::vt_message_id::cursor_down:
            arrow_key = consoleinput::virtual_key::down;
            has_arrow = true;
            enhanced = true;
            break;
        case vtparser::vt_message_id::cursor_backward:
            arrow_key = consoleinput::virtual_key::left;
            has_arrow = true;
            enhanced = true;
            break;
        case vtparser::vt_message_id::cursor_forward:
            arrow_key = consoleinput::virtual_key::right;
            has_arrow = true;
            enhanced = true;
            break;
        case vtparser::vt_message_id::cursor_position:
            // `CSI 1;1H` is Home and `CSI 1;NH` is Home with a modifier; on the
            // output side the same messages are CUP and apply() keeps that meaning.
            if (result.message.payload.position.row == 1)
            {
                arrow_key = consoleinput::virtual_key::home;
                has_arrow = true;
                enhanced = true;
            }
            break;
        case vtparser::vt_message_id::cursor_prev_line:
            arrow_key = consoleinput::virtual_key::end;
            has_arrow = true;
            enhanced = true;
            break;
        // CSI P and CSI S are the only sequences the parser cannot hand over as a
        // key id: their ids are the output-side DCH and scroll-up actions, so the
        // input consumer reinterprets them here.
        case vtparser::vt_message_id::delete_characters:
            arrow_key = consoleinput::virtual_key::f1;
            has_arrow = true;
            break;
        case vtparser::vt_message_id::scroll_up:
            arrow_key = consoleinput::virtual_key::f4;
            has_arrow = true;
            break;
        // CSI Z is back tab on the input side, CBT on the output side.
        case vtparser::vt_message_id::cursor_backward_tab:
            push_key(
                consoleinput::key_event{.key = static_cast<consoleinput::virtual_key>(0x09), .control_state = 0x0010});
            return;
        default:
            break;
        }
        if (has_arrow)
        {
            const auto control_state = arrow_control_state(modifier_of(result), enhanced);
            push_key(consoleinput::key_event{.key = arrow_key, .control_state = control_state});
            return;
        }

        // A key message is fully handled here. Falling through would let the
        // pass-through catch-all at the end replay the raw sequence on top of it.
        if (key.has_value())
        {
            input.push(consoleinput::input_event{*key});
            return;
        }

        char16_t control = 0;
        bool has_control = false;
        switch (result.id)
        {
        case vtparser::vt_message_id::char_control:
        case vtparser::vt_message_id::char_sub:
        case vtparser::vt_message_id::char_nul:
            control = static_cast<char16_t>(result.message.payload.count.value);
            has_control = true;
            break;
        case vtparser::vt_message_id::char_esc:
            control = 0x1B;
            has_control = true;
            break;
        case vtparser::vt_message_id::carriage_return:
        case vtparser::vt_message_id::line_feed:
            control = 0x0D;
            has_control = true;
            break;
        case vtparser::vt_message_id::cursor_forward_tab:
            control = 0x09;
            has_control = true;
            break;
        case vtparser::vt_message_id::char_backspace:
            control = 0x08;
            has_control = true;
            break;
        case vtparser::vt_message_id::char_del:
            control = 0x7F;
            has_control = true;
            break;
        default:
            break;
        }
        if (has_control)
        {
            push_key(consoleinput::key_from_character(control, true));
            push_key(consoleinput::key_from_character(control, false));
            return;
        }

        // feed_input merges consecutive text blocks before calling consume, so a
        // text message reaching here is a complete run on its own.
        if (result.id == vtparser::vt_message_id::continue_text || result.id == vtparser::vt_message_id::text_ascii)
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.message.payload.text}});
            return;
        }

        // 输入方向不改屏幕：到达 vt_in 的图像序列和别的未被请求的序列一样交回应用。
        // 输出方向（write_raw）才调用 apply_image 为它们占位。
        if (result.id == vtparser::vt_message_id::apc_sequence || result.id == vtparser::vt_message_id::dcs_sequence)
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }

        // 解析器只按输出方向的语义建模、输入方向没有对应动作的序列（SGR、擦除、
        // 插入/删除行、滚动、清制表位、保存/恢复光标等）一律原样交回应用，
        // 而不是交给 apply() 静默丢弃。
        if (!result.raw_sequence.empty())
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }

        (void)vtstate::apply(result.id, result.message, screen, state, applier_);
    }

    console_context &context_;
    consoleapi::console_api<Surface> &api_;
    Surface surface_;
    // 终端输入固定按 ANSI 解析（ConPTY 传输始终使用 Win32 输入序列）；
    // 应用原始输出才随 DECANM 在 ANSI/VT52 间切换。
    utility::raw_u16buffer input_raw_;
    vtparser::vt_parser input_parser_;
    utility::raw_u16buffer output_raw_;
    vtparser::vt_parser output_parser_;
    vtstate::state_applier applier_;
    utility::raw_u16string text_;
    std::size_t pending_text_offset_{};
    std::size_t pending_text_size_{};
    bool has_last_win32_virtual_key_{};
    std::uint16_t last_win32_virtual_key_{};
};

} // namespace corehost::console

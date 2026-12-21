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
template <typename Surface>
class console_kernel_ingress
{
  public:
    console_kernel_ingress(console_context &context, consoleapi::console_api<Surface> &api) noexcept
        : context_{context}, api_{api}, input_parser_{input_raw_}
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
            if (result.id == vtparser::vt_message_id::input_text)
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
        (void)api_.output_processor().parse(input);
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
    // consecutive input_text messages here so the parser's block split never
    // reaches the console input queue as extra event boundaries.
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

    void push_key(consoleinput::key_event key)
    {
        context_.input().push(consoleinput::input_event{key});
    }

    void consume(const vtparser::vt_parse_result &result)
    {
        auto &input = context_.input();
        auto &screen = context_.screen();
        auto &state = context_.state();

        // Key messages are converted at most once per parse result.
        const auto key = consoleinput::key_from_message(result.id, result.message);

        if (result.id == vtparser::vt_message_id::key && result.message.payload.key.win32)
        {
            // key_from_message always builds a key for a Win32 payload, so the
            // optional is a precondition rather than a runtime case.
            assert(key.has_value());
            // 按 Ctrl 且未按 Alt 时：Ctrl+C 在 ENABLE_PROCESSED_INPUT 下发 CTRL_C_EVENT，
            // Ctrl+Break 发 CTRL_BREAK_EVENT，两者都只在下行时触发并连同上行一起丢弃；
            // Ctrl+Esc 和 Alt+Esc 直接丢弃。
            if ((key->control_state & 0x0008) != 0 && (key->control_state & 0x0002) == 0)
            {
                const auto vk = std::to_underlying(key->key);
                if (vk == 'C' && state.processed_input())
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
            if (state.virtual_terminal_input())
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
                        input_key.key_repeat =
                            has_last_win32_virtual_key_ && last_win32_virtual_key_ == input_key.virtual_key;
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

        if (result.id == vtparser::vt_message_id::terminal_response)
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }

        if (result.id == vtparser::vt_message_id::focus)
        {
            consoleinput::push_focus_input(input, state, result.message.payload.focus.focused, result.raw_sequence);
            return;
        }

        // `ESC <char>`：开了 ENABLE_VIRTUAL_TERMINAL_INPUT 就原样交回，否则转成
        // 带 Alt 的按键。字符由 payload 携带，不需要再看 raw_sequence。
        if (result.id == vtparser::vt_message_id::esc_character)
        {
            if (state.virtual_terminal_input())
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
        // 影响。解析器把未识别序列报成 unknown_sequence，输入 parser 不会产生
        // 仅属于输出方向的操作 id。
        //
        // VT 输入模式下，终端发来的已识别控制序列也必须原样交给应用；只有
        // Win32 Input Mode、焦点事件和响应文本由本端按专用协议处理。conhost
        // 的输入状态机同样在 VT 输入模式下让普通键序列透传。
        if (state.virtual_terminal_input() && !result.raw_sequence.empty())
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.raw_sequence}});
            return;
        }
        //
        // 整段作为一个 text 事件入队：read() 在队列边界把它展开成逐单元的 down/up 对，
        // 消费方看到的记录与逐字符入队完全一致，而队列只存一个事件、只唤醒一次。
        // 原样入队也意味着不经过键盘映射重新编码。
        if (result.id == vtparser::vt_message_id::unknown_sequence)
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

        // Key, control, text, focus and terminal response messages from the
        // direction-specific input parser already name their input-side
        // operations; this consumer no longer reinterprets output ids.
        if (key.has_value())
        {
            input.push(consoleinput::input_event{*key});
            return;
        }

        if (result.id == vtparser::vt_message_id::input_control)
        {
            const auto control = result.message.payload.control.character;
            push_key(consoleinput::key_from_character(control, true));
            push_key(consoleinput::key_from_character(control, false));
            return;
        }

        if (result.id == vtparser::vt_message_id::input_text)
        {
            input.push(consoleinput::input_event{utility::raw_u16string{result.message.payload.text}});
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

        // Every remaining parser message is either an input message handled
        // above or an output-only sequence mapped to unknown_sequence by the
        // input parser.
        assert(false);
    }

    console_context &context_;
    consoleapi::console_api<Surface> &api_;
    // 终端输入固定按 ANSI 解析（ConPTY 传输始终使用 Win32 输入序列）；
    // 应用输出由 api_ 的共享 vt_output_processor 统一处理。
    utility::raw_u16buffer input_raw_;
    vtparser::vt_parser<vtparser::vt_direction::input> input_parser_;
    utility::raw_u16string text_;
    std::size_t pending_text_offset_{};
    std::size_t pending_text_size_{};
    bool has_last_win32_virtual_key_{};
    std::uint16_t last_win32_virtual_key_{};
};

using host_console_kernel_ingress = console_kernel_ingress<host_console_surface>;

} // namespace corehost::console

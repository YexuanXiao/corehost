#include "notification.hpp"
#include <string>
#include <string_view>
#include <windows.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/base.h>
#include "win32/registry_key.hpp"
#include "win32/string.hpp"

namespace notification
{
using namespace std::literals;
namespace winrt_xml = winrt::Windows::Data::Xml::Dom;
namespace winrt_toast = winrt::Windows::UI::Notifications;

inline constexpr win32::u16cstring_view app_user_model_id = u"CoreHost";

void register_app_user_model_id()
{
    auto key = win32::registry_key{win32::create_allow_exist, win32::predefined_key::hkcu,
                                   u"Software\\Classes\\AppUserModelId\\CoreHost", KEY_WRITE, REG_OPTION_VOLATILE};

    // RegSetValueExW 是 Win32 边界：字面量在这里转成 wchar_t。
    constexpr auto display_name = u"CoreHost";
    constexpr auto value_name = u"DisplayName";
    assert(sizeof(display_name[0]) == sizeof(wchar_t));
    auto result = ::RegSetValueExW(key.get(), reinterpret_cast<const wchar_t *>(value_name), 0, REG_SZ,
                                   reinterpret_cast<const BYTE *>(display_name), sizeof(display_name));
    if (result != ERROR_SUCCESS)
        throw static_cast<win32::error>(result);
}

void append_text(winrt_xml::XmlDocument const &xml, winrt_xml::XmlElement const &binding, win32::u16cstring_view text)
{
    auto text_element = xml.CreateElement(L"text"sv);
    text_element.InnerText(winrt::hstring{win32::as_wide_view(text)});
    binding.AppendChild(text_element);
}

void send(win32::u16cstring_view title, win32::u16cstring_view body, std::span<const action> action_buttons,
          bool sound) noexcept
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        register_app_user_model_id();

        winrt_xml::XmlDocument xml;

        auto toast = xml.CreateElement(L"toast"sv);
        toast.SetAttribute(L"duration"sv, L"short"sv);
        xml.AppendChild(toast);

        auto visual = xml.CreateElement(L"visual"sv);
        toast.AppendChild(visual);

        auto binding = xml.CreateElement(L"binding"sv);
        binding.SetAttribute(L"template"sv, L"ToastGeneric"sv);
        visual.AppendChild(binding);

        append_text(xml, binding, title);
        append_text(xml, binding, body);

        if (!action_buttons.empty())
        {
            auto actions = xml.CreateElement(L"actions"sv);
            toast.AppendChild(actions);

            for (const auto &action_button : action_buttons)
            {
                auto action = xml.CreateElement(L"action"sv);
                action.SetAttribute(L"content"sv, winrt::hstring{win32::as_wide_view(action_button.label)});
                action.SetAttribute(L"arguments"sv, winrt::hstring{win32::as_wide_view(action_button.arguments)});
                action.SetAttribute(L"activationType"sv, L"protocol"sv);
                actions.AppendChild(action);
            }
        }
        if (!sound)
        {
            auto audio = xml.CreateElement(L"audio"sv);
            audio.SetAttribute(L"silent"sv, L"true"sv);
            toast.AppendChild(audio);
        }

        winrt_toast::ToastNotification toast_notification{xml};
        toast_notification.ExpiresOnReboot(true);
        // CreateToastNotifier 是 WinRT 边界，接收 wchar_t 视图。
        winrt_toast::ToastNotificationManager::CreateToastNotifier(
            winrt::hstring{win32::as_wide_view(app_user_model_id)})
            .Show(toast_notification);
    }
    catch (...)
    {
        // Notifications are best-effort diagnostics. Failure to register the
        // AppUserModelId or talk to the shell must not terminate corehost.
    }
}

} // namespace notification

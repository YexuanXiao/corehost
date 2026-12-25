#include "ntapi/path.hpp"
#include "shell/shell.hpp"
#include "utility/abi_string.hpp"
#include "win32/handle.hpp"
#include "win32/process_information.hpp"
#include "win32/string.hpp"

#include <Windows.h>
#include <ShlObj.h>
#include <Shlwapi.h>
#include <shobjidl_core.h>
#include <winrt/base.h>
#include <winternl.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace corehost::msix
{

std::atomic<std::uint32_t> module_object_count{};
std::atomic<std::uint32_t> module_lock_count{};

struct cotaskmem_string
{
    cotaskmem_string() = default;

    ~cotaskmem_string()
    {
        ::CoTaskMemFree(value);
    }

    cotaskmem_string(const cotaskmem_string &) = delete;
    cotaskmem_string &operator=(const cotaskmem_string &) = delete;

    [[nodiscard]] wchar_t **put() noexcept
    {
        return &value;
    }

    [[nodiscard]] wchar_t *get() const noexcept
    {
        return value;
    }

    wchar_t *value{};
};

[[nodiscard]] win32::u16cstring_view localized_title() noexcept
{
    const auto language = ::GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(language))
    {
    case LANG_CHINESE: {
        const auto sublanguage = SUBLANGID(language);
        return sublanguage == SUBLANG_CHINESE_TRADITIONAL || sublanguage == SUBLANG_CHINESE_HONGKONG ||
                       sublanguage == SUBLANG_CHINESE_MACAU
                   ? u"在 CoreHost 中開啟"
                   : u"在 CoreHost 中打开";
    }
    case LANG_JAPANESE:
        return u"CoreHost で開く";
    case LANG_KOREAN:
        return u"CoreHost에서 열기";
    case LANG_GERMAN:
        return u"In CoreHost öffnen";
    case LANG_FRENCH:
        return u"Ouvrir dans CoreHost";
    case LANG_SPANISH:
        return u"Abrir en CoreHost";
    case LANG_ITALIAN:
        return u"Apri in CoreHost";
    case LANG_PORTUGUESE:
        return u"Abrir no CoreHost";
    case LANG_RUSSIAN:
        return u"Открыть в CoreHost";
    case LANG_POLISH:
        return u"Otwórz w CoreHost";
    case LANG_TURKISH:
        return u"CoreHost'ta aç";
    case LANG_DUTCH:
        return u"Openen in CoreHost";
    case LANG_HINDI:
        return u"CoreHost में खोलें";
    case LANG_BENGALI:
        return u"CoreHost-এ খুলুন";
    case LANG_ARABIC:
        return u"فتح في CoreHost";
    case LANG_URDU:
        return u"CoreHost میں کھولیں";
    case LANG_INDONESIAN:
        return u"Buka di CoreHost";
    case LANG_VIETNAMESE:
        return u"Mở trong CoreHost";
    case LANG_MARATHI:
        return u"CoreHost मध्ये उघडा";
    case LANG_TELUGU:
        return u"CoreHost లో తెరవండి";
    case LANG_TAMIL:
        return u"CoreHost இல் திற";
    case LANG_GUJARATI:
        return u"CoreHost માં ખોલો";
    case LANG_PUNJABI:
        return u"CoreHost ਵਿੱਚ ਖੋਲ੍ਹੋ";
    case LANG_PERSIAN:
        return u"باز کردن در CoreHost";
    case LANG_PASHTO:
        return u"په CoreHost کې خلاص کړئ";
    case LANG_HAUSA:
        return u"Buɗe a cikin CoreHost";
    case LANG_SWAHILI:
        return u"Fungua katika CoreHost";
    case LANG_THAI:
        return u"เปิดใน CoreHost";
    case LANG_MALAY:
        return u"Buka dalam CoreHost";
    case LANG_FILIPINO:
        return u"Buksan sa CoreHost";
    default:
        return u"Open in CoreHost";
    }
}

void copy_string(win32::u16cstring_view value, LPWSTR *output)
{
    winrt::check_hresult(output != nullptr ? S_OK : E_POINTER);
    *output = nullptr;
    winrt::check_hresult(::SHStrDupW(corehost::utility::as_win32_c_str(value), output));
}

[[nodiscard]] std::u16string executable_path()
{
    auto path = shell::get_module_path(reinterpret_cast<HMODULE>(&__ImageBase));
    const auto separator = path.find_last_of(u"\\/");
    if (separator == std::u16string::npos)
    {
        return {};
    }
    path.resize(separator + 1);
    path.append(u"corehostw.exe");
    return path;
}

// Quote one argv element using the CreateProcessW/MSVCRT rules. Backslashes
// before a quote are doubled, and trailing backslashes are doubled before the
// closing quote, so a directory root such as C:\ survives intact.
void append_quoted_argument(std::u16string &command_line, std::u16string_view value)
{
    command_line.push_back(u'"');
    std::size_t backslashes = 0;
    for (const char16_t character : value)
    {
        if (character == u'\\')
        {
            ++backslashes;
            continue;
        }
        if (character == u'"')
        {
            command_line.append(backslashes * 2 + 1, u'\\');
            command_line.push_back(u'"');
            backslashes = 0;
            continue;
        }
        command_line.append(backslashes, u'\\');
        backslashes = 0;
        command_line.push_back(character);
    }
    command_line.append(backslashes * 2, u'\\');
    command_line.push_back(u'"');
}

bool is_os_directory(IShellItem &item)
{
    const SFGAOF mask = SFGAO_FILESYSTEM | SFGAO_FOLDER;
    SFGAOF attrs = 0;
    return SUCCEEDED(item.GetAttributes(mask, &attrs)) && (attrs & mask) == mask;
}

struct __declspec(uuid(COREHOST_CLSID_SHELL_COMMAND_STR)) open_corehost_here
    : winrt::implements<open_corehost_here, IExplorerCommand, IObjectWithSite>
{
    open_corehost_here() noexcept
    {
        module_object_count.fetch_add(1, std::memory_order_relaxed);
    }

    ~open_corehost_here() noexcept
    {
        module_object_count.fetch_sub(1, std::memory_order_release);
    }

    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray *items, IBindCtx *) override
    try
    {
        const auto item = location_from_selection_or_site(items);
        if (!item)
        {
            return S_FALSE;
        }

        cotaskmem_string directory;
        winrt::check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, directory.put()));

        const auto executable = executable_path();
        if (executable.empty())
        {
            return E_UNEXPECTED;
        }

        std::u16string command_line;
        command_line.reserve(executable.size() + 32);
        append_quoted_argument(command_line, executable);
        const auto directory_view = corehost::utility::as_u16(win32::wcstring_view{directory.get()});
        command_line.append(u" --startingDirectory ");
        append_quoted_argument(command_line, directory_view);

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_SHOWNORMAL;

        win32::process_information process{};
        const auto created = ::CreateProcessW(reinterpret_cast<LPCWSTR>(executable.c_str()),
                                              reinterpret_cast<LPWSTR>(command_line.data()), nullptr, nullptr, FALSE,
                                              CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr, &startup,
                                              reinterpret_cast<PPROCESS_INFORMATION>(&process));
        winrt::check_hresult(created ? S_OK : HRESULT_FROM_WIN32(::GetLastError()));
        return S_OK;
    }
    catch (...)
    {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray *, LPWSTR *info_tip) override
    {
        if (info_tip == nullptr)
        {
            return E_POINTER;
        }
        *info_tip = nullptr;
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray *, LPWSTR *name) override
    try
    {
        copy_string(localized_title(), name);
        return S_OK;
    }
    catch (...)
    {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray *items, BOOL /*fOkToBeSlow*/, EXPCMDSTATE *state) override
    try
    {
        if (state == nullptr)
            return E_POINTER;
        *state = ECS_HIDDEN;

        DWORD count = 0;
        if (items != nullptr)
        {
            winrt::check_hresult(items->GetCount(&count));
        }

        if (count > 1)
            return S_OK;

        // 背景
        if (count == 0)
        {
            const auto folder = location_from_site();
            if (!folder)
                return S_OK;
            *state = is_os_directory(*folder.get()) ? ECS_ENABLED : ECS_HIDDEN;
            return S_OK;
        }

        // 单选
        winrt::com_ptr<IShellItem> item;
        winrt::check_hresult(items->GetItemAt(0, item.put()));
        *state = is_os_directory(*item.get()) ? ECS_ENABLED : ECS_HIDDEN;
        return S_OK;
    }
    catch (...)
    {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray *, LPWSTR *icon) override
    try
    {
        auto path = executable_path();
        if (path.empty())
        {
            return E_UNEXPECTED;
        }
        path.append(u",0");

        copy_string(win32::u16cstring_view{path.data(), path.size()}, icon);
        return S_OK;
    }
    catch (...)
    {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS *flags) override
    {
        if (flags == nullptr)
        {
            return E_POINTER;
        }
        *flags = ECF_DEFAULT;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID *command_name) override
    {
        if (command_name == nullptr)
        {
            return E_POINTER;
        }
        *command_name = __uuidof(open_corehost_here);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand **commands) override
    {
        if (commands != nullptr)
        {
            *commands = nullptr;
        }
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE SetSite(IUnknown *site) noexcept override
    {
        site_ = nullptr;
        if (site != nullptr)
        {
            site->AddRef();
            site_.attach(site);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void **site) noexcept override
    {
        if (site == nullptr)
        {
            return E_POINTER;
        }
        *site = nullptr;
        if (!site_)
        {
            return E_FAIL;
        }
        return site_->QueryInterface(riid, site);
    }

  private:
    [[nodiscard]] winrt::com_ptr<IShellItem> location_from_site()
    {
        if (!site_)
        {
            return {};
        }

        auto service_provider = site_.try_as<IServiceProvider>();
        if (!service_provider)
        {
            return {};
        }

        winrt::com_ptr<IFolderView> folder_view;
        winrt::check_hresult(service_provider->QueryService(SID_SFolderView, IID_PPV_ARGS(folder_view.put())));

        winrt::com_ptr<IShellItem> folder;
        winrt::check_hresult(folder_view->GetFolder(IID_PPV_ARGS(folder.put())));
        return folder;
    }

    [[nodiscard]] winrt::com_ptr<IShellItem> location_from_selection_or_site(IShellItemArray *items)
    {
        DWORD count = 0;
        if (items != nullptr)
        {
            winrt::check_hresult(items->GetCount(&count));
        }

        if (count != 0)
        {
            winrt::com_ptr<IShellItem> item;
            winrt::check_hresult(items->GetItemAt(0, item.put()));
            return item;
        }

        return location_from_site();
    }

    winrt::com_ptr<IUnknown> site_;
};

struct class_factory : winrt::implements<class_factory, IClassFactory>
{
    class_factory() noexcept
    {
        module_object_count.fetch_add(1, std::memory_order_relaxed);
    }

    ~class_factory() noexcept
    {
        module_object_count.fetch_sub(1, std::memory_order_release);
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *outer, REFIID riid, void **object) noexcept override
    try
    {
        if (outer != nullptr)
        {
            return CLASS_E_NOAGGREGATION;
        }
        if (object == nullptr)
        {
            return E_POINTER;
        }
        *object = nullptr;

        auto instance = winrt::make<open_corehost_here>();
        winrt::check_hresult(instance->QueryInterface(riid, object));
        return S_OK;
    }
    catch (...)
    {
        return winrt::to_hresult();
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) noexcept override
    {
        if (lock)
        {
            module_lock_count.fetch_add(1, std::memory_order_relaxed);
        }
        else
        {
            module_lock_count.fetch_sub(1, std::memory_order_release);
        }
        return S_OK;
    }
};

} // namespace corehost::msix

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **object)
try
{
    if (object == nullptr)
    {
        return E_POINTER;
    }
    *object = nullptr;
    if (clsid != __uuidof(corehost::msix::open_corehost_here))
    {
        return CLASS_E_CLASSNOTAVAILABLE;
    }

    auto factory = winrt::make<corehost::msix::class_factory>();
    winrt::check_hresult(factory->QueryInterface(riid, object));
    return S_OK;
}
catch (...)
{
    return winrt::to_hresult();
}

STDAPI DllCanUnloadNow()
{
    return corehost::msix::module_object_count.load(std::memory_order_acquire) == 0 &&
                   corehost::msix::module_lock_count.load(std::memory_order_acquire) == 0
               ? S_OK
               : S_FALSE;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        ::DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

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

// NtCreateFile with FILE_DIRECTORY_FILE fails with STATUS_NOT_A_DIRECTORY
// before returning a handle when the target is not a directory. The caller
// supplies the already-converted NT path.
[[nodiscard]] bool is_nt_directory(win32::wcstring_view nt_path)
{
    UNICODE_STRING nt_name{
        .Length = static_cast<USHORT>(nt_path.size() * sizeof(wchar_t)),
        .MaximumLength = static_cast<USHORT>(nt_path.size() * sizeof(wchar_t)),
        .Buffer = const_cast<wchar_t *>(nt_path.c_str()),
    };

    OBJECT_ATTRIBUTES attributes{};
    InitializeObjectAttributes(&attributes, &nt_name, OBJ_CASE_INSENSITIVE, nullptr, nullptr);

    IO_STATUS_BLOCK status_block{};
    win32::handle handle;
    const auto status =
        ::NtCreateFile(handle.put(), FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attributes, &status_block, nullptr,
                       FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                       FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
    return NT_SUCCESS(status);
}

[[nodiscard]] [[nodiscard]] bool is_win32_network_path(std::wstring_view path) noexcept
{
    // Win32 形式下，以 \\ 开头即为 UNC 网络路径
    // 要求 \\ 之后至少有一个非反斜杠字符（服务器名），排除 \\ 和 \\\ 这类无效输入
    return path.size() > 2 && path[0] == L'\\' && path[1] == L'\\' && path[2] != L'\\';
}

[[nodiscard]] bool is_nt_directory(IShellItem &item)
{
    // 此电脑、网络、回收站、控制面板、库等虚拟文件夹在这里返回 E_INVALIDARG 或空串
    cotaskmem_string path;
    if (item.GetDisplayName(SIGDN_FILESYSPATH, path.put()) != S_OK || path.get() == nullptr || *path.get() == L'\0')
    {
        return false;
    }

    // UNC/SMB 直接放行，避免网络慢查。
    const std::wstring_view path_view{path.get()};
    if (is_win32_network_path(path_view))
    {
        return true;
    }

    // 只接受绝对路径；dos_to_nt_path 会拒绝相对路径和已经是 NT 路径的输入。
    auto nt_path = ntpath::dos_to_nt_path(path.get());
    if (nt_path.empty())
    {
        return false;
    }

    // 本地路径：NtCreateFile + FILE_DIRECTORY_FILE，非目录直接失败
    return is_nt_directory(win32::wcstring_view{nt_path.data(), nt_path.size()});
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
        command_line.reserve(executable.size() + 2);
        command_line.push_back(u'"');
        command_line.append(executable);
        command_line.push_back(u'"');

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_SHOWNORMAL;

        win32::process_information process{};
        const auto created = ::CreateProcessW(reinterpret_cast<LPCWSTR>(executable.c_str()),
                                              reinterpret_cast<LPWSTR>(command_line.data()), nullptr, nullptr, FALSE,
                                              CREATE_UNICODE_ENVIRONMENT, nullptr, directory.get(), &startup,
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

    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray *items, BOOL, EXPCMDSTATE *state) override
    try
    {
        if (state == nullptr)
        {
            return E_POINTER;
        }

        *state = ECS_HIDDEN;

        DWORD count = 0;
        if (items != nullptr)
        {
            winrt::check_hresult(items->GetCount(&count));
        }

        if (count != 0)
        {
            for (DWORD i = 0; i < count; ++i)
            {
                winrt::com_ptr<IShellItem> item;
                winrt::check_hresult(items->GetItemAt(i, item.put()));
                if (!is_nt_directory(*item.get()))
                {
                    return S_OK;
                }
            }
            *state = ECS_ENABLED;
            return S_OK;
        }

        const auto folder = location_from_site();
        *state = folder && is_nt_directory(*folder.get()) ? ECS_ENABLED : ECS_HIDDEN;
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

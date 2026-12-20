#include <Windows.h>
#include <combaseapi.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>

#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{
struct find_window
{
    DWORD process_id{};
    HWND window{};
};

BOOL CALLBACK find_window_callback(HWND window, LPARAM context)
{
    auto *state = reinterpret_cast<find_window *>(context);
    DWORD process_id{};
    ::GetWindowThreadProcessId(window, &process_id);
    if (process_id == state->process_id && ::IsWindowVisible(window))
    {
        state->window = window;
        return FALSE;
    }
    return TRUE;
}

void release(IUnknown *object) noexcept
{
    if (object != nullptr)
    {
        object->Release();
    }
}
} // namespace

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: test_uia <corehostw.exe>\n");
        return EXIT_FAILURE;
    }

    std::string narrow_path{argv[1]};
    std::u16string path(narrow_path.begin(), narrow_path.end());
    std::u16string command =
        u"\"" + path + u"\" powershell.exe -NoProfile -Command \"Write-Output UIA-HELLO; Start-Sleep -Seconds 10\"";

    HWND cache_guard = ::CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 1, 1, nullptr, nullptr,
                                         ::GetModuleHandleW(nullptr), nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (::CreateProcessW(nullptr, reinterpret_cast<LPWSTR>(command.data()), nullptr, nullptr, FALSE, 0, nullptr,
                         nullptr, &startup, &process) == FALSE)
    {
        std::fprintf(stderr, "CreateProcess failed: %lu\n", ::GetLastError());
        return EXIT_FAILURE;
    }

    ::WaitForInputIdle(process.hProcess, 5000);

    find_window state{};
    state.process_id = process.dwProcessId;
    for (int attempt = 0; attempt < 100 && state.window == nullptr; ++attempt)
    {
        ::EnumWindows(&find_window_callback, reinterpret_cast<LPARAM>(&state));
        if (state.window == nullptr)
        {
            ::Sleep(50);
        }
    }
    if (state.window != nullptr)
    {
        wchar_t cls[128]{};
        wchar_t txt[128]{};
        ::GetClassNameW(state.window, cls, static_cast<int>(std::size(cls)));
        ::GetWindowTextW(state.window, txt, static_cast<int>(std::size(txt)));
        std::fwprintf(stderr, L"window class=[%ls] title=[%ls] hwnd=%p\n", cls, txt, state.window);
    }

    if (state.window == nullptr)
    {
        std::fprintf(stderr, "corehostw window not found\n");
        ::TerminateProcess(process.hProcess, 1);
        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        return EXIT_FAILURE;
    }

    (void)::SendMessageW(state.window, WM_GETOBJECT, 0, static_cast<LPARAM>(UiaRootObjectId));

    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
    {
        std::fprintf(stderr, "CoInitializeEx failed\n");
        ::TerminateProcess(process.hProcess, 1);
        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        return EXIT_FAILURE;
    }

    int result = EXIT_FAILURE;
    IUIAutomation *automation = nullptr;
    IUIAutomationElement *root = nullptr;
    IUIAutomationTextPattern *text_pattern = nullptr;
    IUIAutomationScrollPattern *scroll_pattern = nullptr;
    IUIAutomationTextRange *range = nullptr;
    BSTR text = nullptr;

    if (SUCCEEDED(::CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation))) &&
        SUCCEEDED(automation->ElementFromHandle(state.window, &root)))
    {
        CONTROLTYPEID control_type{};
        bool found = false;
        const auto type_hr = root->get_CurrentControlType(&control_type);
        const auto pattern_hr = root->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&text_pattern));
        std::fprintf(stderr, "uia control_type=%u type_hr=%08x pattern_hr=%08x\n", static_cast<unsigned>(control_type),
                     static_cast<unsigned>(type_hr), static_cast<unsigned>(pattern_hr));
        if (SUCCEEDED(type_hr) && control_type == UIA_DocumentControlTypeId && SUCCEEDED(pattern_hr))
        {
            for (int attempt = 0; attempt < 50 && !found; ++attempt)
            {
                if (text != nullptr)
                {
                    ::SysFreeString(text);
                    text = nullptr;
                }
                release(range);
                range = nullptr;
                const auto range_hr = text_pattern->get_DocumentRange(&range);
                const auto text_hr = range != nullptr ? range->GetText(-1, &text) : E_FAIL;
                if (text != nullptr)
                {
                    std::fprintf(stderr, "uia text_hr=%08x len=%zu\n", static_cast<unsigned>(text_hr),
                                 static_cast<std::size_t>(std::wcslen(text)));
                    std::fwprintf(stderr, L"uia text=[%ls]\n", text);
                }
                else
                {
                    std::fprintf(stderr, "uia range_hr=%08x text_hr=%08x text=null\n", static_cast<unsigned>(range_hr),
                                 static_cast<unsigned>(text_hr));
                }
                if (SUCCEEDED(text_hr) && text != nullptr && std::wcsstr(text, L"UIA-HELLO") != nullptr)
                {
                    found = true;
                }
                if (!found)
                {
                    ::Sleep(100);
                }
            }
        }
        if (found && SUCCEEDED(root->GetCurrentPatternAs(UIA_ScrollPatternId, IID_PPV_ARGS(&scroll_pattern))) &&
            scroll_pattern != nullptr)
        {
            result = EXIT_SUCCESS;
        }
        else
        {
            std::fprintf(stderr, "UIA text pattern did not expose UIA-HELLO\n");
        }
    }
    else
    {
        std::fprintf(stderr, "UIA provider unavailable\n");
    }

    if (text != nullptr)
    {
        ::SysFreeString(text);
    }
    release(range);
    release(text_pattern);
    release(scroll_pattern);
    release(root);
    release(automation);
    if (cache_guard != nullptr)
    {
        ::DestroyWindow(cache_guard);
    }
    ::CoUninitialize();

    if (result == EXIT_SUCCESS)
    {
        if (::PostMessageW(state.window, WM_CLOSE, 0, 0) == FALSE ||
            ::WaitForSingleObject(process.hProcess, 10000) != WAIT_OBJECT_0)
        {
            std::fprintf(stderr, "corehostw did not exit after WM_CLOSE\n");
            result = EXIT_FAILURE;
            (void)::TerminateProcess(process.hProcess, 1);
        }
    }
    else
    {
        (void)::TerminateProcess(process.hProcess, 1);
    }
    (void)::WaitForSingleObject(process.hProcess, 5000);
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    return result;
}

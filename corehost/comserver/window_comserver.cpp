#include "window_comserver.hpp"

#include "comserver_handoff.hpp"

#include "com/clsid.hpp"
#include "com/com_base.hpp"
#include "com/com_ptr.hpp"
#include "com/register.hpp"
#include "utility/log.hpp"
#include "win32/error.hpp"
#include "win32/com_apartment.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>
#include <objbase.h>

#include <mutex>

namespace corehost::comserver
{

namespace
{

struct window_console_handoff final : com::implements<window_console_handoff, IConsoleHandoff, IClassFactory>
{
    win32::event &notifier_event;
    window_handoff_result &result;

    window_console_handoff(win32::event &n, window_handoff_result &r) noexcept : notifier_event(n), result(r)
    {
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *outer, REFIID riid, void **obj) noexcept override
    {
        if (outer)
            return CLASS_E_NOAGGREGATION;
        return QueryInterface(riid, obj);
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE EstablishHandoff(HANDLE server, HANDLE input_event, PCCONSOLE_PORTABLE_ATTACH_MSG msg,
                                               HANDLE signal_pipe, HANDLE inbox_process, HANDLE *process) override
    try
    {
        std::unique_lock lock{notifier_event, std::adopt_lock};
        LOG("window COM handoff received server=%p event=%p msg=%p signal=%p inbox=%p", server, input_event, msg,
            signal_pipe, inbox_process);

        if (!process)
            return E_INVALIDARG;
        *process = nullptr;

        auto dup_server = win32::duplicate_handle(win32::handle_view(server));
        auto dup_event = win32::duplicate_handle(win32::handle_view(input_event));
        auto dup_signal = win32::duplicate_handle(win32::handle_view(signal_pipe));
        const auto connect_info = read_connect_message(dup_server.view(), msg);

        result.connect = make_connect_result(connect_info, msg);
        apply_connect_size(result, connect_info);
        result.server = std::move(dup_server);
        result.event = std::move(dup_event);
        result.signal = std::move(dup_signal);

        auto proc = win32::duplicate_self();
        *process = proc.release();
        LOG("window COM handoff prepared server=%p size=%ux%u", result.server.get(), result.size.columns,
            result.size.rows);
        return S_OK;
    }
    catch (...)
    {
        LOG("serious: window COM handoff failed");
        return E_FAIL;
    }
};

} // namespace

window_handoff_result window_com_server_entry()
{
    LOG("window COM server entry started");
    window_handoff_result result{};
    win32::com_apartment apartment{COINIT_MULTITHREADED};
    win32::event notifier_event{win32::create_tag, true, false};
    auto handoff = com::make<window_console_handoff>(notifier_event, result);
    auto factory = handoff.as<IClassFactory>();
    auto registration = com::register_object(clsid::corehost_console, factory);
    notifier_event.wait();
    LOG("window COM server entry returning server=%p", result.server.get());
    return result;
}

} // namespace corehost::comserver

#pragma once

#include "win32/event.hpp"

#include <Windows.h>
#include <winrt/base.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>

#include <cstdint>
#include <optional>
#include <utility>

namespace corehost::window
{

// Owns the UIA provider/root object and its factory for one HWND. The window
// source installs the factory and forwards WM_GETOBJECT to this state; the
// state returns a handled result or no result for DefWindowProc. All access,
// including notification and disconnect, is on the window/UI thread; this
// state has no lock.
class window_uia_root_state
{
  public:
    using create_fn = IRawElementProviderSimple *(*)(void *);

    template <typename Factory>
    static IRawElementProviderSimple *invoke_factory(void *context) noexcept
    {
        return static_cast<Factory *>(context)->create();
    }

    template <typename Factory>
    void set_factory(Factory &factory) noexcept
    {
        factory_context_ = &factory;
        factory_ = &window_uia_root_state::invoke_factory<Factory>;
    }

    void wait_enabled() noexcept
    {
        enable_event_.wait();
    }

    void signal_enabled() noexcept
    {
        enable_event_.set();
    }

    void wait_shutdown() noexcept
    {
        shutdown_event_.wait();
    }

    [[nodiscard]] std::optional<LRESULT> handle_get_object(HWND hwnd, WPARAM wparam, LPARAM lparam) noexcept
    {
        if (root_.get() == nullptr && factory_ != nullptr)
        {
            if (IRawElementProviderSimple *provider = factory_(factory_context_); provider != nullptr)
            {
                root_.attach(provider);
            }
        }
        if (root_.get() != nullptr && static_cast<LONG>(lparam) == UiaRootObjectId)
        {
            return ::UiaReturnRawElementProvider(hwnd, wparam, lparam, root_.get());
        }
        return std::nullopt;
    }

    void notify_text_changed(std::uint64_t epoch) noexcept
    {
        if (epoch == epoch_ && text_initialized_)
        {
            return;
        }
        epoch_ = epoch;
        text_initialized_ = true;
        if (root_.get() != nullptr && ::UiaClientsAreListening())
        {
            (void)::UiaRaiseAutomationEvent(root_.get(), UIA_Text_TextChangedEventId);
        }
    }

    // Called on the window thread. Detach the root before disconnecting so a
    // re-entrant WM_GETOBJECT cannot return the provider being disconnected.
    void disconnect() noexcept
    {
        factory_ = nullptr;
        factory_context_ = nullptr;
        auto provider = std::move(root_);
        if (provider)
        {
            (void)::UiaDisconnectProvider(provider.get());
            ::UiaDisconnectAllProviders();
        }
        epoch_ = 0;
        text_initialized_ = false;
        shutdown_event_.set();
        enable_event_.set();
    }

  private:
    winrt::com_ptr<IRawElementProviderSimple> root_;
    create_fn factory_{};
    void *factory_context_{};
    bool text_initialized_{};
    std::uint64_t epoch_{};
    win32::event enable_event_{win32::create_tag, true, false};
    win32::event shutdown_event_{win32::create_tag, true, false};
};

} // namespace corehost::window

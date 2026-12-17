#pragma once

#include "uia_provider.hpp"
#include "win32/srwlock.hpp"

#include <Windows.h>
#include <winrt/base.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>

#include <cstdint>
#include <mutex>

namespace corehost::window
{
// Owns the app-level UIA provider/event objects and the lock/epoch used to
// publish text-change notifications. Provider construction remains with the
// app; this state installs and disconnects the objects it receives.
class window_uia_provider_state
{
  public:
    template <typename ProviderFactory>
    IRawElementProviderSimple *install(ProviderFactory &&make)
    {
        std::unique_lock lock{lock_};
        auto provider = make();
        provider_ = provider.as<IRawElementProviderSimple>();
        events_ = provider.as<IUiaEvents>();
        return provider_.get();
    }

    [[nodiscard]] winrt::com_ptr<IUiaEvents> events_for_text_change(std::uint64_t epoch)
    {
        std::unique_lock lock{lock_};
        if (epoch == epoch_ && text_initialized_)
        {
            return {};
        }
        epoch_ = epoch;
        text_initialized_ = true;
        return events_;
    }

    void disconnect() noexcept
    {
        std::unique_lock lock{lock_};
        if (!provider_)
        {
            return;
        }
        (void)::UiaDisconnectProvider(provider_.get());
        ::UiaDisconnectAllProviders();
        provider_ = nullptr;
        events_ = nullptr;
    }

  private:
    win32::srwlock lock_;
    winrt::com_ptr<IRawElementProviderSimple> provider_;
    winrt::com_ptr<IUiaEvents> events_;
    bool text_initialized_{};
    std::uint64_t epoch_{};
};
} // namespace corehost::window

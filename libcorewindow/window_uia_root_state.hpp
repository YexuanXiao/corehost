#pragma once

#include "win32/srwlock.hpp"

#include <Windows.h>
#include <winrt/base.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>

#include <mutex>
#include <optional>

namespace corehost::window
{
// Owns the raw UIA root object and its lock/factory for one HWND. The window
// source installs the factory/root and forwards WM_GETOBJECT to this state;
// the state returns a handled result or no result for DefWindowProc.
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
        std::unique_lock lock{lock_};
        factory_context_ = &factory;
        factory_ = &window_uia_root_state::invoke_factory<Factory>;
    }

    void disable() noexcept
    {
        std::unique_lock lock{lock_};
        factory_ = nullptr;
        factory_context_ = nullptr;
        set_root_locked(nullptr);
    }

    void set_root(IRawElementProviderSimple *root) noexcept
    {
        std::unique_lock lock{lock_};
        set_root_locked(root);
    }

    [[nodiscard]] std::optional<LRESULT> handle_get_object(HWND hwnd, WPARAM wparam, LPARAM lparam) noexcept
    {
        std::unique_lock lock{lock_};
        if (root_.get() == nullptr && factory_ != nullptr)
        {
            set_root_locked(factory_(factory_context_));
        }
        if (root_.get() != nullptr && static_cast<LONG>(lparam) == UiaRootObjectId)
        {
            return ::UiaReturnRawElementProvider(hwnd, wparam, lparam, root_.get());
        }
        return std::nullopt;
    }

  private:
    void set_root_locked(IRawElementProviderSimple *root) noexcept
    {
        if (root_.get() == root)
        {
            return;
        }
        root_ = nullptr;
        if (root != nullptr)
        {
            root->AddRef();
            root_.attach(root);
        }
    }

    win32::srwlock lock_;
    winrt::com_ptr<IRawElementProviderSimple> root_;
    create_fn factory_{};
    void *factory_context_{};
};
} // namespace corehost::window

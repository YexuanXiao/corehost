// ── win32/process_information.hpp ────────────────────────────
// PROCESS_INFORMATION RAII 包装
//
// 成员 layout 与 PROCESS_INFORMATION 逐字段匹配,
// 可通过 reinterpret_cast<PPROCESS_INFORMATION>(&pi) 直接传入
// CreateProcess / CreateProcessAsUser。
//
// 析构时自动 CloseHandle(hThread) 和 CloseHandle(hProcess)。

#pragma once
#include "win32/handle.hpp"

namespace win32
{

struct process_information
{
    win32::handle h_process{};
    win32::handle h_thread{};
    DWORD process_id = 0;
    DWORD thread_id = 0;
};

static_assert(sizeof(::PROCESS_INFORMATION) == sizeof(process_information));

constexpr int proc_thread_attribute_list_size(int count) noexcept
{
    // PROC_THREAD_ATTRIBUTE_LIST 的已知布局大小；调用方据此一次性分配，
    // 不必先调 InitializeProcThreadAttributeList(nullptr, ...) 探测。
    if (count == 0)
        return 0;
#if defined(_M_X64) || defined(_M_ARM64)
    return 24 + count * 24;
#elif defined(_M_IX86)
    return 20 + count * 12;
#else
    return 0;
#endif
}

template <std::size_t AttributeCount>
class proc_thread_attribute_list
{
    static_assert(AttributeCount != 0);

  public:
    proc_thread_attribute_list()
    {
        SIZE_T size = buffer_.size();
        if (::InitializeProcThreadAttributeList(list(), static_cast<DWORD>(AttributeCount), 0, &size) == FALSE)
        {
            std::abort();
        }
    }

    ~proc_thread_attribute_list()
    {
        ::DeleteProcThreadAttributeList(list());
    }

    proc_thread_attribute_list(const proc_thread_attribute_list &) = delete;
    proc_thread_attribute_list &operator=(const proc_thread_attribute_list &) = delete;
    proc_thread_attribute_list(proc_thread_attribute_list &&) = delete;
    proc_thread_attribute_list &operator=(proc_thread_attribute_list &&) = delete;

    LPPROC_THREAD_ATTRIBUTE_LIST get() noexcept
    {
        return list();
    }

  private:
    static constexpr SIZE_T capacity_bytes = proc_thread_attribute_list_size(AttributeCount);

    LPPROC_THREAD_ATTRIBUTE_LIST list() noexcept
    {
        return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer_.data());
    }

    alignas(PPROC_THREAD_ATTRIBUTE_LIST) std::array<std::byte, capacity_bytes> buffer_{};
};

} // namespace win32

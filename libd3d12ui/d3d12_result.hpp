#pragma once

#include <Windows.h>
#include <dxgi.h>
#include <winrt/base.h>

namespace corehost::d3d12ui
{
enum class device_result : unsigned char
{
    success,
    device_lost,
    failed,
};

[[nodiscard]] inline device_result classify_result(HRESULT result) noexcept
{
    if (SUCCEEDED(result))
    {
        return device_result::success;
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET || result == DXGI_ERROR_DEVICE_HUNG ||
        result == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
    {
        return device_result::device_lost;
    }
    return device_result::failed;
}

// 分类结果；不可恢复的失败（device_result::failed）直接抛出，让调用方只处理
// 成功和 device_lost 两条路径。各 D3D12 组件原本各写了一份同名的私有成员，
// 实现完全一致，统一到这里。
[[nodiscard]] inline device_result check_result(HRESULT result)
{
    const auto classified = classify_result(result);
    if (classified == device_result::failed)
    {
        winrt::throw_hresult(result);
    }
    return classified;
}
} // namespace corehost::d3d12ui

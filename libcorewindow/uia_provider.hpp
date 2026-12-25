#pragma once

#include <Windows.h>
#include <combaseapi.h>

#include "cell_grid_layout.hpp"
#include "libconsole/console_context.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libscreen/whitespace.hpp"
#include "utility/log.hpp"
#include "utility/raw_buffer.hpp"

#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>
#include <UIAutomationClient.h>
#include <oleauto.h>

#include <winrt/base.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace corehost::window
{

inline void lowercase_ascii(std::u16string &value)
{
    for (auto &character : value)
    {
        if (character >= u'A' && character <= u'Z')
        {
            character = static_cast<char16_t>(character - u'A' + u'a');
        }
    }
}

class uia_provider;

class uia_text_range : public winrt::implements<uia_text_range, ITextRangeProvider>
{
  public:
    uia_text_range(uia_provider &owner, std::size_t start, std::size_t end) noexcept
        : owner_{owner}, start_{start}, end_{end}
    {
    }

    HRESULT STDMETHODCALLTYPE Clone(ITextRangeProvider **result) override;
    HRESULT STDMETHODCALLTYPE Compare(ITextRangeProvider *range, BOOL *result) override;
    HRESULT STDMETHODCALLTYPE CompareEndpoints(TextPatternRangeEndpoint endpoint, ITextRangeProvider *range,
                                               TextPatternRangeEndpoint target_endpoint, int *result) override;
    HRESULT STDMETHODCALLTYPE ExpandToEnclosingUnit(TextUnit unit) override;
    HRESULT STDMETHODCALLTYPE FindAttribute(TEXTATTRIBUTEID attribute, VARIANT value, BOOL backward,
                                            ITextRangeProvider **result) override;
    HRESULT STDMETHODCALLTYPE FindText(BSTR text, BOOL backward, BOOL ignore_case,
                                       ITextRangeProvider **result) override;
    HRESULT STDMETHODCALLTYPE GetAttributeValue(TEXTATTRIBUTEID attribute, VARIANT *value) override;
    HRESULT STDMETHODCALLTYPE GetBoundingRectangles(SAFEARRAY **rectangles) override;
    HRESULT STDMETHODCALLTYPE GetEnclosingElement(IRawElementProviderSimple **element) override;
    HRESULT STDMETHODCALLTYPE GetText(int max_length, BSTR *text) override;
    HRESULT STDMETHODCALLTYPE Move(TextUnit unit, int count, int *moved) override;
    HRESULT STDMETHODCALLTYPE MoveEndpointByUnit(TextPatternRangeEndpoint endpoint, TextUnit unit, int count,
                                                 int *moved) override;
    HRESULT STDMETHODCALLTYPE MoveEndpointByRange(TextPatternRangeEndpoint endpoint, ITextRangeProvider *range,
                                                  TextPatternRangeEndpoint target_endpoint) override;
    HRESULT STDMETHODCALLTYPE Select() override;
    HRESULT STDMETHODCALLTYPE AddToSelection() override;
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override;
    HRESULT STDMETHODCALLTYPE ScrollIntoView(BOOL align_to_top) override;
    HRESULT STDMETHODCALLTYPE GetChildren(SAFEARRAY **children) override;

    [[nodiscard]] std::size_t start() const noexcept
    {
        return start_;
    }
    [[nodiscard]] std::size_t end() const noexcept
    {
        return end_;
    }

  private:
    void normalize() noexcept
    {
        if (start_ > end_)
        {
            std::swap(start_, end_);
        }
    }

    uia_provider &owner_;
    std::size_t start_{};
    std::size_t end_{};
};

// UIA 需要的滚动动作必须落到真实渲染器上；这里用函数指针 + 上下文传递。
struct uia_scroll_target
{
    void *context{};
    void (*rows)(void *, double){};
    void (*select)(void *, std::size_t, std::size_t, std::size_t, std::size_t){};
    void (*presented_layout)(void *, cell_grid_layout &){};
    void (*presented_scroll)(void *, interop::scroll_rows &, interop::history_row_count &){};
};

struct uia_text_snapshot
{
    std::u16string text;
    utility::raw_byte_vector<std::size_t> row_offsets;
    utility::raw_byte_vector<std::size_t> row_lengths;
    std::size_t history{};
    std::size_t visible_rows{};
    std::size_t width{};
    corehost::console::selection_range selection{};
    screen::coord cursor{};
};

struct uia_document_metrics
{
    std::size_t history{};
    std::size_t visible_rows{};
    std::size_t width{};
};

// Caller holds the console lock.
inline void fill_document_metrics(const corehost::console::console_context &context,
                                  uia_document_metrics &result) noexcept
{
    const auto &screen = context.screen();
    result.history = screen.history_size();
    result.visible_rows = static_cast<std::size_t>(screen.height());
    result.width = static_cast<std::size_t>(screen.width());
}

// Caller holds the console lock and has repaired any stale history layout.
// The renderer selection, when present, is the active visual selection;
// otherwise the console state's selection is exposed.
inline void fill_text_snapshot(corehost::console::console_context &context,
                               const corehost::console::selection_range *renderer_selection, uia_text_snapshot &result)
{
    const auto &screen = context.screen();
    const auto &state = context.state();
    const auto history = screen.history_size();
    const auto visible_rows = static_cast<std::size_t>(screen.height());
    const auto width = static_cast<std::size_t>(screen.width());
    const auto rows = static_cast<std::size_t>(
        interop::scroll_total_rows(interop::to_history_row_count(history), interop::to_row_count(visible_rows)));

    result.text.clear();
    result.row_offsets.clear();
    result.row_lengths.clear();
    result.row_offsets.reserve(rows);
    result.row_lengths.reserve(rows);
    result.history = history;
    result.visible_rows = visible_rows;
    result.width = width;

    if (renderer_selection != nullptr)
    {
        result.selection = *renderer_selection;
    }
    else if (const auto &selection = state.selection(); selection.active)
    {
        result.selection = selection;
        result.selection.anchor_y = interop::to_virtual_row_index(selection.anchor_y + history);
        result.selection.caret_y = interop::to_virtual_row_index(selection.caret_y + history);
    }
    else
    {
        result.selection = {};
    }
    result.cursor = screen.cursor_position();

    std::u16string line;
    for (std::size_t y = 0; y < rows; ++y)
    {
        result.row_offsets.push_back(result.text.size());
        screen.virtual_line_text_into(y, line);
        while (!line.empty() && is_white_space(line.back()))
        {
            line.pop_back();
        }
        result.row_lengths.push_back(line.size());
        result.text.append(line);
        if (y + 1 < rows)
        {
            result.text.append(u"\r\n");
        }
    }

    while (result.row_offsets.size() > 1 && result.row_lengths.back() == 0)
    {
        result.row_offsets.pop_back();
        result.row_lengths.pop_back();
        if (result.text.size() >= 2)
        {
            result.text.resize(result.text.size() - 2);
        }
    }
}

struct uia_document_target
{
    void *context{};
    void (*snapshot)(void *, uia_text_snapshot &){};
    void (*metrics)(void *, uia_document_metrics &){};
};

class uia_provider : public winrt::implements<uia_provider, IRawElementProviderSimple, IRawElementProviderFragment,
                                              IRawElementProviderFragmentRoot, ITextProvider, IScrollProvider>
{
  public:
    uia_provider(HWND window, uia_document_target document, uia_scroll_target scroll) noexcept
        : window_{window}, document_{document}, scroll_{scroll}
    {
    }

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions *options) override;
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown **provider) override;
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT *value) override;
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple **provider) override;

    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction, IRawElementProviderFragment **fragment) override;
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY **runtime_id) override;
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect *rectangle) override;
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY **roots) override;
    HRESULT STDMETHODCALLTYPE SetFocus() override;
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot **root) override;

    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y,
                                                       IRawElementProviderFragment **fragment) override;
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment **fragment) override;

    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY **selection) override;
    HRESULT STDMETHODCALLTYPE GetVisibleRanges(SAFEARRAY **ranges) override;
    HRESULT STDMETHODCALLTYPE RangeFromChild(IRawElementProviderSimple *child, ITextRangeProvider **range) override;
    HRESULT STDMETHODCALLTYPE RangeFromPoint(UiaPoint point, ITextRangeProvider **range) override;
    HRESULT STDMETHODCALLTYPE get_DocumentRange(ITextRangeProvider **range) override;
    HRESULT STDMETHODCALLTYPE get_SupportedTextSelection(SupportedTextSelection *supported) override;

    HRESULT STDMETHODCALLTYPE Scroll(ScrollAmount horizontal, ScrollAmount vertical) override;
    HRESULT STDMETHODCALLTYPE SetScrollPercent(double horizontal_percent, double vertical_percent) override;
    HRESULT STDMETHODCALLTYPE get_HorizontalScrollPercent(double *percent) override;
    HRESULT STDMETHODCALLTYPE get_VerticalScrollPercent(double *percent) override;
    HRESULT STDMETHODCALLTYPE get_HorizontalViewSize(double *size) override;
    HRESULT STDMETHODCALLTYPE get_VerticalViewSize(double *size) override;
    HRESULT STDMETHODCALLTYPE get_HorizontallyScrollable(BOOL *scrollable) override;
    HRESULT STDMETHODCALLTYPE get_VerticallyScrollable(BOOL *scrollable) override;

    using text_snapshot = uia_text_snapshot;

    [[nodiscard]] text_snapshot snapshot();
    [[nodiscard]] std::size_t character_offset(std::size_t row, std::size_t column,
                                               const text_snapshot &snapshot) const;
    [[nodiscard]] std::pair<std::size_t, std::size_t> selection_offsets(text_snapshot &snapshot);
    [[nodiscard]] static std::pair<std::size_t, std::size_t> locate_offset(const text_snapshot &snapshot,
                                                                           std::size_t offset);
    [[nodiscard]] winrt::com_ptr<ITextRangeProvider> make_range(std::size_t start, std::size_t end);
    void select_offsets(std::size_t start, std::size_t end);

    [[nodiscard]] HWND window() const noexcept
    {
        return window_;
    }

  private:
    HWND window_{};
    uia_document_target document_{};
    uia_scroll_target scroll_{};
};

inline HRESULT uia_text_range::Clone(ITextRangeProvider **result)
{
    if (result == nullptr)
    {
        return E_POINTER;
    }
    auto clone = owner_.make_range(start_, end_);
    clone.copy_to(result);
    return clone != nullptr ? S_OK : E_OUTOFMEMORY;
}

inline HRESULT uia_text_range::Compare(ITextRangeProvider *range, BOOL *result)
{
    if (range == nullptr || result == nullptr)
    {
        return E_INVALIDARG;
    }
    auto *other = dynamic_cast<uia_text_range *>(range);
    if (other == nullptr)
    {
        return E_INVALIDARG;
    }
    *result = start_ == other->start_ && end_ == other->end_;
    return S_OK;
}

inline HRESULT uia_text_range::CompareEndpoints(TextPatternRangeEndpoint endpoint, ITextRangeProvider *range,
                                                TextPatternRangeEndpoint target_endpoint, int *result)
{
    if (range == nullptr || result == nullptr)
    {
        return E_INVALIDARG;
    }
    auto *other = dynamic_cast<uia_text_range *>(range);
    if (other == nullptr)
    {
        return E_INVALIDARG;
    }
    const auto first = endpoint == TextPatternRangeEndpoint_Start ? start_ : end_;
    const auto second = target_endpoint == TextPatternRangeEndpoint_Start ? other->start_ : other->end_;
    *result = first < second ? -1 : first > second ? 1 : 0;
    return S_OK;
}

inline HRESULT uia_text_range::ExpandToEnclosingUnit(TextUnit unit)
{
    auto snapshot = owner_.snapshot();
    if (start_ >= snapshot.text.size())
    {
        return S_OK;
    }
    if (unit == TextUnit_Line)
    {
        auto begin = snapshot.text.rfind(u'\n', start_);
        begin = begin == std::u16string::npos ? 0 : begin + 1;
        auto finish = snapshot.text.find(u'\n', end_);
        finish = finish == std::u16string::npos ? snapshot.text.size() : finish;
        start_ = begin;
        end_ = finish;
    }
    normalize();
    return S_OK;
}

inline HRESULT uia_text_range::FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL, ITextRangeProvider **result)
{
    if (result != nullptr)
    {
        *result = nullptr;
    }
    return S_FALSE;
}

inline HRESULT uia_text_range::FindText(BSTR text, BOOL backward, BOOL ignore_case, ITextRangeProvider **result)
{
    if (result == nullptr)
    {
        return E_POINTER;
    }
    *result = nullptr;
    if (text == nullptr)
    {
        return S_FALSE;
    }
    auto snapshot = owner_.snapshot();
    std::u16string needle;
    for (auto *cursor = text; *cursor != 0; ++cursor)
    {
        needle.push_back(static_cast<char16_t>(*cursor));
    }
    if (needle.empty())
    {
        return S_FALSE;
    }
    auto haystack = snapshot.text;
    auto search = needle;
    if (ignore_case)
    {
        lowercase_ascii(haystack);
        lowercase_ascii(search);
    }
    const auto found = backward ? haystack.rfind(search) : haystack.find(search);
    if (found == std::u16string::npos)
    {
        return S_FALSE;
    }
    auto found_range = owner_.make_range(found, found + search.size());
    found_range.copy_to(result);
    return found_range != nullptr ? S_OK : E_OUTOFMEMORY;
}

inline HRESULT uia_text_range::GetAttributeValue(TEXTATTRIBUTEID, VARIANT *value)
{
    if (value == nullptr)
    {
        return E_POINTER;
    }
    VariantInit(value);
    return S_OK;
}

inline HRESULT uia_text_range::GetBoundingRectangles(SAFEARRAY **rectangles)
{
    if (rectangles == nullptr)
    {
        return E_POINTER;
    }
    *rectangles = SafeArrayCreateVector(VT_R8, 0, 0);
    return *rectangles != nullptr ? S_OK : E_OUTOFMEMORY;
}

inline HRESULT uia_text_range::GetEnclosingElement(IRawElementProviderSimple **element)
{
    if (element == nullptr)
    {
        return E_POINTER;
    }
    return owner_.QueryInterface(__uuidof(IRawElementProviderSimple), reinterpret_cast<void **>(element));
}

inline HRESULT uia_text_range::GetText(int max_length, BSTR *text)
{
    if (text == nullptr)
    {
        return E_POINTER;
    }
    *text = nullptr;
    auto snapshot = owner_.snapshot();
    const auto begin = std::min(start_, snapshot.text.size());
    auto count = std::min(end_, snapshot.text.size()) - begin;
    if (max_length >= 0)
    {
        count = std::min<std::size_t>(count, static_cast<std::size_t>(max_length));
    }
    *text =
        SysAllocStringLen(reinterpret_cast<const OLECHAR *>(snapshot.text.data() + begin), static_cast<UINT>(count));
    return *text != nullptr ? S_OK : E_OUTOFMEMORY;
}

inline HRESULT uia_text_range::Move(TextUnit unit, int count, int *moved)
{
    auto snapshot = owner_.snapshot();
    const auto length = snapshot.text.size();
    std::size_t delta = 0;
    if (unit == TextUnit_Character)
    {
        delta = static_cast<std::size_t>(std::abs(count));
    }
    else if (unit == TextUnit_Line)
    {
        while (delta < length && snapshot.text[delta] != u'\n')
        {
            ++delta;
        }
        if (delta < length)
        {
            ++delta;
        }
        delta *= static_cast<std::size_t>(std::abs(count));
    }
    else
    {
        delta = static_cast<std::size_t>(std::abs(count));
    }
    delta = std::min(delta, length);
    const auto amount = count < 0 ? -static_cast<std::ptrdiff_t>(delta) : static_cast<std::ptrdiff_t>(delta);
    const auto new_start = std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(start_) + amount, 0,
                                                      static_cast<std::ptrdiff_t>(length));
    const auto new_end =
        std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(end_) + amount, 0, static_cast<std::ptrdiff_t>(length));
    const auto actual = std::abs(new_start - static_cast<std::ptrdiff_t>(start_));
    start_ = static_cast<std::size_t>(new_start);
    end_ = static_cast<std::size_t>(new_end);
    normalize();
    if (moved != nullptr)
    {
        *moved = count < 0 ? -static_cast<int>(actual) : static_cast<int>(actual);
    }
    return S_OK;
}

inline HRESULT uia_text_range::MoveEndpointByUnit(TextPatternRangeEndpoint endpoint, TextUnit unit, int count,
                                                  int *moved)
{
    if (moved != nullptr)
    {
        *moved = 0;
    }
    auto snapshot = owner_.snapshot();
    const auto length = snapshot.text.size();
    auto &value = endpoint == TextPatternRangeEndpoint_Start ? start_ : end_;
    const auto delta = static_cast<std::ptrdiff_t>(std::abs(count));
    const auto amount = count < 0 ? -delta : delta;
    const auto next =
        std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(value) + amount, 0, static_cast<std::ptrdiff_t>(length));
    if (unit == TextUnit_Line && next != 0 && next != length)
    {
        const auto found = snapshot.text.find(amount > 0 ? u'\n' : u'\n', static_cast<std::size_t>(next));
        if (found != std::u16string::npos)
        {
            value = amount > 0 ? found + 1 : found;
            if (moved != nullptr)
            {
                *moved = count < 0 ? -1 : 1;
            }
            normalize();
            return S_OK;
        }
    }
    if (moved != nullptr)
    {
        *moved = static_cast<int>(next - static_cast<std::ptrdiff_t>(value));
    }
    value = static_cast<std::size_t>(next);
    normalize();
    return S_OK;
}

inline HRESULT uia_text_range::MoveEndpointByRange(TextPatternRangeEndpoint endpoint, ITextRangeProvider *range,
                                                   TextPatternRangeEndpoint target_endpoint)
{
    if (range == nullptr)
    {
        return E_INVALIDARG;
    }
    auto *other = dynamic_cast<uia_text_range *>(range);
    if (other == nullptr)
    {
        return E_INVALIDARG;
    }
    auto &value = endpoint == TextPatternRangeEndpoint_Start ? start_ : end_;
    value = target_endpoint == TextPatternRangeEndpoint_Start ? other->start_ : other->end_;
    normalize();
    return S_OK;
}

inline HRESULT uia_text_range::Select()
{
    owner_.select_offsets(start_, end_);
    return S_OK;
}

inline HRESULT uia_text_range::AddToSelection()
{
    return Select();
}

inline HRESULT uia_text_range::RemoveFromSelection()
{
    return S_OK;
}

inline HRESULT uia_text_range::ScrollIntoView(BOOL)
{
    return S_OK;
}

inline HRESULT uia_text_range::GetChildren(SAFEARRAY **children)
{
    if (children == nullptr)
    {
        return E_POINTER;
    }
    *children = SafeArrayCreateVector(VT_UNKNOWN, 0, 0);
    return *children != nullptr ? S_OK : E_OUTOFMEMORY;
}

inline HRESULT uia_provider::get_ProviderOptions(ProviderOptions *options)
{
    if (options == nullptr)
    {
        return E_POINTER;
    }
    *options = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
}

inline HRESULT uia_provider::GetPatternProvider(PATTERNID pattern, IUnknown **provider)
{
    if (provider == nullptr)
    {
        return E_POINTER;
    }
    *provider = nullptr;
    if (pattern == UIA_TextPatternId)
    {
        *provider = static_cast<ITextProvider *>(this);
        AddRef();
        return S_OK;
    }
    if (pattern == UIA_ScrollPatternId)
    {
        *provider = static_cast<IScrollProvider *>(this);
        AddRef();
        return S_OK;
    }
    return S_OK;
}

inline HRESULT uia_provider::GetPropertyValue(PROPERTYID property, VARIANT *value)
{
    if (value == nullptr)
    {
        return E_POINTER;
    }
    VariantInit(value);
    switch (property)
    {
    case UIA_NamePropertyId: {
        wchar_t title[512]{};
        const auto length = ::GetWindowTextW(window_, title, static_cast<int>(std::size(title)));
        value->vt = VT_BSTR;
        value->bstrVal = SysAllocStringLen(title, static_cast<UINT>(length));
        return S_OK;
    }
    case UIA_ControlTypePropertyId:
        value->vt = VT_I4;
        value->lVal = UIA_DocumentControlTypeId;
        return S_OK;
    case UIA_IsContentElementPropertyId:
    case UIA_IsControlElementPropertyId:
    case UIA_IsKeyboardFocusablePropertyId:
        value->vt = VT_BOOL;
        value->boolVal = VARIANT_TRUE;
        return S_OK;
    case UIA_HasKeyboardFocusPropertyId:
        value->vt = VT_BOOL;
        value->boolVal = ::GetFocus() == window_ ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
    case UIA_FrameworkIdPropertyId:
        value->vt = VT_BSTR;
        value->bstrVal = SysAllocString(L"corehost");
        return S_OK;
    case UIA_ClassNamePropertyId:
        value->vt = VT_BSTR;
        value->bstrVal = SysAllocString(L"corehost console");
        return S_OK;
    case UIA_NativeWindowHandlePropertyId:
        value->vt = VT_I4;
        value->lVal = static_cast<LONG>(reinterpret_cast<INT_PTR>(window_));
        return S_OK;
    default:
        return S_OK;
    }
}

inline HRESULT uia_provider::get_HostRawElementProvider(IRawElementProviderSimple **provider)
{
    if (provider == nullptr)
    {
        return E_POINTER;
    }
    return ::UiaHostProviderFromHwnd(window_, provider);
}

inline HRESULT uia_provider::Navigate(NavigateDirection, IRawElementProviderFragment **fragment)
{
    if (fragment == nullptr)
    {
        return E_POINTER;
    }
    *fragment = nullptr;
    return S_OK;
}

inline HRESULT uia_provider::GetRuntimeId(SAFEARRAY **runtime_id)
{
    if (runtime_id == nullptr)
    {
        return E_POINTER;
    }
    *runtime_id = SafeArrayCreateVector(VT_I4, 0, 3);
    if (*runtime_id == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    LONG values[2]{UiaAppendRuntimeId, static_cast<LONG>(reinterpret_cast<INT_PTR>(window_))};
    for (LONG index = 0; index < 2; ++index)
    {
        SafeArrayPutElement(*runtime_id, &index, &values[index]);
    }
    return S_OK;
}

inline HRESULT uia_provider::get_BoundingRectangle(UiaRect *rectangle)
{
    if (rectangle == nullptr)
    {
        return E_POINTER;
    }
    RECT bounds{};
    if (::GetWindowRect(window_, &bounds) == FALSE)
    {
        return HRESULT_FROM_WIN32(::GetLastError());
    }
    *rectangle =
        UiaRect{static_cast<double>(bounds.left), static_cast<double>(bounds.top),
                static_cast<double>(bounds.right - bounds.left), static_cast<double>(bounds.bottom - bounds.top)};
    return S_OK;
}

inline HRESULT uia_provider::GetEmbeddedFragmentRoots(SAFEARRAY **roots)
{
    if (roots == nullptr)
    {
        return E_POINTER;
    }
    *roots = nullptr;
    return S_OK;
}

inline HRESULT uia_provider::SetFocus()
{
    ::SetForegroundWindow(window_);
    ::SetFocus(window_);
    return S_OK;
}

inline HRESULT uia_provider::get_FragmentRoot(IRawElementProviderFragmentRoot **root)
{
    if (root == nullptr)
    {
        return E_POINTER;
    }
    *root = static_cast<IRawElementProviderFragmentRoot *>(this);
    AddRef();
    return S_OK;
}

inline HRESULT uia_provider::ElementProviderFromPoint(double, double, IRawElementProviderFragment **fragment)
{
    if (fragment == nullptr)
    {
        return E_POINTER;
    }
    *fragment = static_cast<IRawElementProviderFragment *>(this);
    AddRef();
    return S_OK;
}

inline HRESULT uia_provider::GetFocus(IRawElementProviderFragment **fragment)
{
    if (fragment == nullptr)
    {
        return E_POINTER;
    }
    *fragment = static_cast<IRawElementProviderFragment *>(this);
    AddRef();
    return S_OK;
}

inline HRESULT uia_provider::GetSelection(SAFEARRAY **selection)
{
    if (selection == nullptr)
    {
        return E_POINTER;
    }
    *selection = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
    if (*selection == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    auto snapshot = this->snapshot();
    const auto [start, end] = selection_offsets(snapshot);
    auto range = make_range(start, end);
    if (range == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    LONG index = 0;
    SafeArrayPutElement(*selection, &index, static_cast<ITextRangeProvider *>(range.get()));
    range.detach();
    return S_OK;
}

inline HRESULT uia_provider::GetVisibleRanges(SAFEARRAY **ranges)
{
    if (ranges == nullptr)
    {
        return E_POINTER;
    }
    *ranges = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
    if (*ranges == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    auto snapshot = this->snapshot();
    auto range = make_range(0, snapshot.text.size());
    if (range == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    LONG index = 0;
    SafeArrayPutElement(*ranges, &index, static_cast<ITextRangeProvider *>(range.get()));
    range.detach();
    return S_OK;
}

inline HRESULT uia_provider::RangeFromChild(IRawElementProviderSimple *, ITextRangeProvider **range)
{
    return get_DocumentRange(range);
}

inline HRESULT uia_provider::RangeFromPoint(UiaPoint, ITextRangeProvider **range)
{
    return get_DocumentRange(range);
}

inline HRESULT uia_provider::get_DocumentRange(ITextRangeProvider **range)
{
    if (range == nullptr)
    {
        return E_POINTER;
    }
    auto snapshot = this->snapshot();
    auto document = make_range(0, snapshot.text.size());
    document.copy_to(range);
    return document != nullptr ? S_OK : E_OUTOFMEMORY;
}

inline HRESULT uia_provider::get_SupportedTextSelection(SupportedTextSelection *supported)
{
    if (supported == nullptr)
    {
        return E_POINTER;
    }
    *supported = SupportedTextSelection_Single;
    return S_OK;
}

inline HRESULT uia_provider::Scroll(ScrollAmount horizontal, ScrollAmount vertical)
{
    if (horizontal != ScrollAmount_NoAmount)
    {
        return S_FALSE;
    }
    // 滚动必须驱动真实渲染器：镜像里的 scroll 值由 worker 用 scroll state 的权威值覆盖，写镜像等于丢弃。
    uia_document_metrics metrics{};
    assert(document_.metrics != nullptr);
    document_.metrics(document_.context, metrics);
    const auto page = static_cast<double>(metrics.visible_rows);
    switch (vertical)
    {
    case ScrollAmount_LargeDecrement:
        scroll_.rows(scroll_.context, page);
        break;
    case ScrollAmount_SmallDecrement:
        scroll_.rows(scroll_.context, 1.0);
        break;
    case ScrollAmount_LargeIncrement:
        scroll_.rows(scroll_.context, -page);
        break;
    case ScrollAmount_SmallIncrement:
        scroll_.rows(scroll_.context, -1.0);
        break;
    default:
        break;
    }
    return S_OK;
}

inline HRESULT uia_provider::SetScrollPercent(double horizontal_percent, double vertical_percent)
{
    if (horizontal_percent != UIA_ScrollPatternNoScroll)
    {
        return S_FALSE;
    }
    cell_grid_layout layout{};
    interop::scroll_rows row{};
    interop::history_row_count history{};
    assert(scroll_.presented_layout != nullptr && scroll_.presented_scroll != nullptr);
    scroll_.presented_layout(scroll_.context, layout);
    scroll_.presented_scroll(scroll_.context, row, history);
    if (history == 0)
    {
        return S_OK;
    }
    const auto percent = std::clamp(vertical_percent, 0.0, 100.0);
    const auto row_height = std::max(1.0, static_cast<double>(layout.cell_height()));
    const auto max_pixels = static_cast<double>(history) * row_height;
    const auto target = max_pixels * (1.0 - percent / 100.0);
    const auto current_pixels = static_cast<double>(row) * row_height;
    const auto delta = (target - current_pixels) / row_height;
    scroll_.rows(scroll_.context, delta);
    return S_OK;
}

inline HRESULT uia_provider::get_HorizontalScrollPercent(double *percent)
{
    if (percent == nullptr)
    {
        return E_POINTER;
    }
    *percent = UIA_ScrollPatternNoScroll;
    return S_OK;
}

inline HRESULT uia_provider::get_VerticalScrollPercent(double *percent)
{
    if (percent == nullptr)
    {
        return E_POINTER;
    }
    cell_grid_layout layout{};
    interop::scroll_rows row{};
    interop::history_row_count history{};
    assert(scroll_.presented_layout != nullptr && scroll_.presented_scroll != nullptr);
    scroll_.presented_layout(scroll_.context, layout);
    scroll_.presented_scroll(scroll_.context, row, history);
    const auto row_height = std::max(1.0, static_cast<double>(layout.cell_height()));
    const auto max_pixels = static_cast<double>(history) * row_height;
    const auto current_pixels = static_cast<double>(row) * row_height;
    *percent = max_pixels <= 0.0 ? 100.0 : 100.0 * (1.0 - current_pixels / max_pixels);
    return S_OK;
}

inline HRESULT uia_provider::get_HorizontalViewSize(double *size)
{
    if (size == nullptr)
    {
        return E_POINTER;
    }
    *size = 100.0;
    return S_OK;
}

inline HRESULT uia_provider::get_VerticalViewSize(double *size)
{
    if (size == nullptr)
    {
        return E_POINTER;
    }
    uia_document_metrics metrics{};
    assert(document_.metrics != nullptr);
    document_.metrics(document_.context, metrics);
    const auto total = interop::scroll_total_rows(interop::to_history_row_count(metrics.history),
                                                  interop::to_row_count(metrics.visible_rows));
    *size = total == 0 ? 100.0 : 100.0 * static_cast<double>(metrics.visible_rows) / static_cast<double>(total);
    return S_OK;
}

inline HRESULT uia_provider::get_HorizontallyScrollable(BOOL *scrollable)
{
    if (scrollable == nullptr)
    {
        return E_POINTER;
    }
    *scrollable = FALSE;
    return S_OK;
}

inline HRESULT uia_provider::get_VerticallyScrollable(BOOL *scrollable)
{
    if (scrollable == nullptr)
    {
        return E_POINTER;
    }
    uia_document_metrics metrics{};
    assert(document_.metrics != nullptr);
    document_.metrics(document_.context, metrics);
    *scrollable = metrics.history != 0 ? TRUE : FALSE;
    return S_OK;
}

inline uia_provider::text_snapshot uia_provider::snapshot()
{
    assert(document_.snapshot != nullptr);
    text_snapshot result;
    document_.snapshot(document_.context, result);
    return result;
}

inline std::size_t uia_provider::character_offset(std::size_t row, std::size_t column,
                                                  const text_snapshot &snapshot) const
{
    if (snapshot.row_offsets.empty())
    {
        return 0;
    }
    row = std::min(row, snapshot.row_offsets.size() - 1);
    return snapshot.row_offsets[row] + std::min(column, snapshot.row_lengths[row]);
}

inline std::pair<std::size_t, std::size_t> uia_provider::selection_offsets(text_snapshot &snapshot)
{
    const auto selection = snapshot.selection;
    if (selection.active)
    {
        auto start = character_offset(selection.anchor_y, selection.anchor_x, snapshot);
        auto end = character_offset(selection.caret_y, selection.caret_x, snapshot);
        if (start > end)
        {
            std::swap(start, end);
        }
        return {start, end};
    }
    const auto cursor = snapshot.cursor;
    const auto offset = character_offset(snapshot.history + static_cast<std::size_t>(cursor.y), cursor.x, snapshot);
    return {offset, offset};
}

inline winrt::com_ptr<ITextRangeProvider> uia_provider::make_range(std::size_t start, std::size_t end)
{
    return winrt::make<uia_text_range>(*this, start, end);
}

// Maps a flat text offset to (row, column) inside the snapshot. A static member so
// the caller needs no capturing closure.
inline std::pair<std::size_t, std::size_t> uia_provider::locate_offset(const text_snapshot &snapshot,
                                                                       std::size_t offset)
{
    std::size_t row = 0;
    while (row + 1 < snapshot.row_offsets.size() && snapshot.row_offsets[row + 1] <= offset)
    {
        ++row;
    }
    const auto column =
        std::min(offset, snapshot.row_offsets[row] + snapshot.row_lengths[row]) - snapshot.row_offsets[row];
    return std::pair{row, column};
}

inline void uia_provider::select_offsets(std::size_t start, std::size_t end)
{
    auto snapshot = this->snapshot();
    const auto [anchor_y, anchor_x] = locate_offset(snapshot, start);
    const auto [caret_y, caret_x] = locate_offset(snapshot, end);
    // 选区属于控制台状态：写镜像会被下一帧 sync_from 覆盖，必须回调真实所有者。
    scroll_.select(scroll_.context, anchor_x, anchor_y, caret_x, caret_y);
}

} // namespace corehost::window

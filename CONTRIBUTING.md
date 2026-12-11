# Contributing

corehost welcomes any contributions, even AI ones, but the following conditions must be met: the first paragraph of the PR description must be written by a human; issue must be a clear way to reproduce; the patch must be clear; and tests should be included where possible.

## Coding style

No C++ standard library feature that is defective due to Microsoft STL defects should be used; banned.txt contains an incomplete list.

Exceptions should only be caught at COM boundaries to ensure they do not propagate to other programs; other code should not catch exceptions.

final and override should only be used on COM classes.

Use enum class instead of enum.

std::unique_ptr should only be used at raw C API callback boundaries.

In-program bug checks should use assertions.

std::wstring and wchar_t should only be used at Win32 boundaries. win32::\*cstring_view should be preferred over std::\*string_view.

Except for use in callbacks, lambda expressions are disabled.
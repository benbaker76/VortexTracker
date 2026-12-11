// libvt: private helper for the module loaders' message boxes, which the
// C# code raised with AppEvents.SendEvent(EventType.MessageBox, text,
// caption, buttons, icon). Kept in one place so the call matches whatever
// AppEvents.SendEvent returns.
#pragma once

#include "vt/AppEvents.h"

#include <any>
#include <string>
#include <type_traits>

namespace vt::moduledata {

// (int)AppEvents.SendEvent(...): the dialog result (6 = Yes).
template <typename R>
int EventResultToInt(const R& r)
{
    if constexpr (std::is_same_v<R, std::any>) {
        if (const int* p = std::any_cast<int>(&r))
            return *p;
        return 0;
    } else if constexpr (std::is_convertible_v<R, int>) {
        return static_cast<int>(r);
    } else {
        return 0;
    }
}

inline int ShowMessageBox(const std::string& text, const std::string& caption,
                          MyMessageBoxButtons buttons, MyMessageBoxIcon icon)
{
    using R = decltype(AppEvents::SendEvent(EventType::MessageBox, text, caption, buttons, icon));
    if constexpr (std::is_void_v<R>) {
        AppEvents::SendEvent(EventType::MessageBox, text, caption, buttons, icon);
        return 0;
    } else {
        return EventResultToInt(AppEvents::SendEvent(EventType::MessageBox, text, caption, buttons, icon));
    }
}

} // namespace vt::moduledata

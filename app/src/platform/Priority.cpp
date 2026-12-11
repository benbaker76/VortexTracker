#include "platform/Priority.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <sys/resource.h>
#endif

namespace platform {

void ApplyPriority(int priority)
{
    static int applied = -1;
    if (priority == applied)
        return;
    applied = priority;
#if defined(_WIN32)
    SetPriorityClass(GetCurrentProcess(), priority == 1 ? HIGH_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
#elif !defined(__EMSCRIPTEN__)
    setpriority(PRIO_PROCESS, 0, priority == 1 ? -5 : 0);
#endif
}

} // namespace platform

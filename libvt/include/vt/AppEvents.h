// libvt: events from the library to the host UI (port of LibVT/AppEvents.cs).
//
// libvt has no UI. It raises events two ways:
//  * PostEvent: fire and forget; queued for the host, which drains the queue
//    with TryDequeue (on its UI thread, e.g. once per frame).
//  * SendEvent: the library wants an answer (AppEventArgs::Result), e.g. a
//    message box's button (an int: 6 = Yes, as WinForms DialogResult).
//
// SendEvent behaviour:
//  1. IsOnUIThread is set and returns true: Dispatcher is called right away
//     (std::logic_error if Dispatcher is not set, as the C# threw).
//  2. IsOnUIThread is not set (a headless host such as vtcli): Dispatcher is
//     called right away on the calling thread if set; otherwise the event is
//     dropped and an empty std::any is returned. (The C# queued the event and
//     waited for ever, which deadlocks without a UI.)
//  3. Otherwise (a UI thread exists and this is not it): the event is queued
//     and the caller waits until the host calls Complete() on it, at most
//     SendEventTimeout (negative: for ever, as the C# did). On timeout the
//     call returns an empty std::any; the event stays in the queue and the
//     host may still complete it later (it is shared, so this is safe).
//
// A host that handles a dequeued event must call Complete() when it is done
// (setting Result first), or a SendEvent caller waits for its timeout.
#pragma once

#include <any>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace vt {

enum class MyMessageBoxButtons {
    OK,
    OKCancel,
    AbortRetryIgnore,
    YesNoCancel,
    YesNo,
    RetryCancel
};

enum class MyMessageBoxIcon {
    None = 0,
    Hand = 16,
    Question = 32,
    Exclamation = 48,
    Asterisk = 64,
    Stop = 16,
    Error = 16,
    Warning = 48,
    Information = 64
};

enum class EventType {
    None = 0,
    MessageBox,
    RedrawTracks,
    PlayingOff,
    FinalizeWO,
    SetControlsForExport,
    SetChannelsAllocation,
    SetFromAndToPosition,
    SetChildPositions,
    ChangePositions,
    RestartPlayingPosition,
    RestorePositionAndPattern,
    RerollToLine,
    RerollToLineNum,
    GetPosition,
    StopAndRestart,
    FXMDialog,
    UpdatePerformanceStats,
    ProgressBar,
    DoEvents
};

const char* ToString(EventType type);

class AppEventArgs {
public:
    // Parameters as passed to PostEvent/SendEvent. String literals are
    // stored as std::string; everything else as its decayed type (int, bool,
    // MyMessageBoxButtons, ...).
    AppEventArgs(vt::EventType type, std::vector<std::any> parameters);

    AppEventArgs(const AppEventArgs&) = delete;
    AppEventArgs& operator=(const AppEventArgs&) = delete;

    const vt::EventType EventType;
    const std::vector<std::any> Params;

    // Set by the host before Complete().
    std::any Result;

    bool IsCompleted() const;
    void Wait();
    // false if the timeout passed first.
    bool Wait(std::chrono::milliseconds timeout);
    void Complete();

    // "EventType=X[, Params=[...]][, Result=...]". Parameters of types other
    // than string/int/bool/double/enums print as their type name.
    std::string ToString() const;

private:
    mutable std::mutex _mutex;
    std::condition_variable _cv;
    bool _isCompleted = false;
};

class AppEvents {
public:
    // Set by the host: is the calling thread the UI thread?
    inline static std::function<bool()> IsOnUIThread;
    // Set by the host: handles an event synchronously (sets e.Result).
    inline static std::function<void(AppEventArgs&)> Dispatcher;
    // How long SendEvent waits off the UI thread (negative: for ever).
    inline static std::chrono::milliseconds SendEventTimeout{5000};

    template <class... Args>
    static void PostEvent(vt::EventType type, Args&&... parameters)
    {
        Enqueue(std::make_shared<AppEventArgs>(type, MakeParams(std::forward<Args>(parameters)...)));
    }

    template <class... Args>
    static std::any SendEvent(vt::EventType type, Args&&... parameters)
    {
        return Send(std::make_shared<AppEventArgs>(type, MakeParams(std::forward<Args>(parameters)...)));
    }

    static bool TryDequeue(std::shared_ptr<AppEventArgs>& e);
    static void ClearEvent(vt::EventType type);
    static void ClearAllEvents();

private:
    template <class T>
    static std::any MakeParam(T&& value)
    {
        using D = std::decay_t<T>;
        if constexpr (std::is_same_v<D, const char*> || std::is_same_v<D, char*>)
            return std::any(std::string(value));
        else
            return std::any(D(std::forward<T>(value)));
    }

    template <class... Args>
    static std::vector<std::any> MakeParams(Args&&... parameters)
    {
        std::vector<std::any> params;
        params.reserve(sizeof...(Args));
        (params.push_back(MakeParam(std::forward<Args>(parameters))), ...);
        return params;
    }

    static void Enqueue(std::shared_ptr<AppEventArgs> e);
    static std::any Send(const std::shared_ptr<AppEventArgs>& e);

    static std::mutex& QueueMutex();
    static std::deque<std::shared_ptr<AppEventArgs>>& Queue();
};

} // namespace vt

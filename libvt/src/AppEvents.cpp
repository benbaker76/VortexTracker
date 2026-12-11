// libvt: port of LibVT/AppEvents.cs.

#include "vt/AppEvents.h"

#include <stdexcept>
#include <typeinfo>

namespace vt {

const char* ToString(EventType type)
{
    switch (type) {
    case EventType::None: return "None";
    case EventType::MessageBox: return "MessageBox";
    case EventType::RedrawTracks: return "RedrawTracks";
    case EventType::PlayingOff: return "PlayingOff";
    case EventType::FinalizeWO: return "FinalizeWO";
    case EventType::SetControlsForExport: return "SetControlsForExport";
    case EventType::SetChannelsAllocation: return "SetChannelsAllocation";
    case EventType::SetFromAndToPosition: return "SetFromAndToPosition";
    case EventType::SetChildPositions: return "SetChildPositions";
    case EventType::ChangePositions: return "ChangePositions";
    case EventType::RestartPlayingPosition: return "RestartPlayingPosition";
    case EventType::RestorePositionAndPattern: return "RestorePositionAndPattern";
    case EventType::RerollToLine: return "RerollToLine";
    case EventType::RerollToLineNum: return "RerollToLineNum";
    case EventType::GetPosition: return "GetPosition";
    case EventType::StopAndRestart: return "StopAndRestart";
    case EventType::FXMDialog: return "FXMDialog";
    case EventType::UpdatePerformanceStats: return "UpdatePerformanceStats";
    case EventType::ProgressBar: return "ProgressBar";
    case EventType::DoEvents: return "DoEvents";
    }
    return "?";
}

namespace {

std::string AnyToString(const std::any& a)
{
    if (!a.has_value())
        return "null";
    if (const auto* s = std::any_cast<std::string>(&a))
        return *s;
    if (const auto* i = std::any_cast<int>(&a))
        return std::to_string(*i);
    if (const auto* b = std::any_cast<bool>(&a))
        return *b ? "True" : "False";
    if (const auto* d = std::any_cast<double>(&a))
        return std::to_string(*d);
    if (const auto* e = std::any_cast<EventType>(&a))
        return ToString(*e);
    if (const auto* m = std::any_cast<MyMessageBoxButtons>(&a))
        return std::to_string(static_cast<int>(*m));
    if (const auto* m = std::any_cast<MyMessageBoxIcon>(&a))
        return std::to_string(static_cast<int>(*m));
    return a.type().name();
}

} // namespace

// ---------------------------------------------------------------------------

AppEventArgs::AppEventArgs(vt::EventType type, std::vector<std::any> parameters)
    : EventType(type), Params(std::move(parameters))
{
}

bool AppEventArgs::IsCompleted() const
{
    std::lock_guard lock(_mutex);
    return _isCompleted;
}

void AppEventArgs::Wait()
{
    std::unique_lock lock(_mutex);
    _cv.wait(lock, [&] { return _isCompleted; });
}

bool AppEventArgs::Wait(std::chrono::milliseconds timeout)
{
    std::unique_lock lock(_mutex);
    return _cv.wait_for(lock, timeout, [&] { return _isCompleted; });
}

void AppEventArgs::Complete()
{
    {
        std::lock_guard lock(_mutex);
        if (_isCompleted)
            return;
        _isCompleted = true;
    }
    _cv.notify_all();
}

std::string AppEventArgs::ToString() const
{
    std::string s = "EventType=";
    s += vt::ToString(EventType);

    if (!Params.empty()) {
        s += ", Params=[";
        for (size_t i = 0; i < Params.size(); i++) {
            if (i > 0)
                s += ", ";
            s += AnyToString(Params[i]);
        }
        s += "]";
    }

    if (IsCompleted())
        s += ", Result=" + AnyToString(Result);

    return s;
}

// ---------------------------------------------------------------------------

std::mutex& AppEvents::QueueMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::deque<std::shared_ptr<AppEventArgs>>& AppEvents::Queue()
{
    static std::deque<std::shared_ptr<AppEventArgs>> queue;
    return queue;
}

void AppEvents::Enqueue(std::shared_ptr<AppEventArgs> e)
{
    std::lock_guard lock(QueueMutex());
    Queue().push_back(std::move(e));
}

std::any AppEvents::Send(const std::shared_ptr<AppEventArgs>& e)
{
    if (IsOnUIThread) {
        if (IsOnUIThread()) {
            if (!Dispatcher)
                throw std::logic_error("Dispatcher must be set to handle events on UI thread.");
            Dispatcher(*e);
            e->Complete();
            return e->Result;
        }
    } else {
        // No UI thread registered: nobody would drain the queue.
        if (Dispatcher) {
            Dispatcher(*e);
            e->Complete();
            return e->Result;
        }
        return {};
    }

    Enqueue(e);

    if (SendEventTimeout.count() < 0)
        e->Wait();
    else if (!e->Wait(SendEventTimeout))
        return {};

    return e->Result;
}

bool AppEvents::TryDequeue(std::shared_ptr<AppEventArgs>& e)
{
    std::lock_guard lock(QueueMutex());
    if (Queue().empty())
        return false;
    e = std::move(Queue().front());
    Queue().pop_front();
    return true;
}

void AppEvents::ClearEvent(vt::EventType type)
{
    std::lock_guard lock(QueueMutex());
    auto& queue = Queue();
    std::deque<std::shared_ptr<AppEventArgs>> remaining;
    for (auto& evt : queue)
        if (evt->EventType != type)
            remaining.push_back(std::move(evt));
    queue.swap(remaining);
}

void AppEvents::ClearAllEvents()
{
    std::lock_guard lock(QueueMutex());
    Queue().clear();
}

} // namespace vt

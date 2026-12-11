// libvt: port of LibVT/Modules/VTModule_MidiWorker.cs.
//
// The player (on the audio thread) snapshots each tick into a bounded queue
// without blocking; a worker thread hands the snapshots to
// VTModule::PlaybackEvent. As in C#: capacity 100, a full queue drops the
// event, the worker polls its stop flag every 100 ms, StopEventWorker waits
// up to 1 s for it (and then lets it go, as a C# background thread).
//
// Differences: the thread starts on the first queued event instead of in a
// static constructor, and it is stopped automatically at program exit.

#include "vt/VTModule.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace vt {

namespace {

constexpr size_t BoundedCapacity = 100;

// Shared with the thread, so a thread let go by StopEventWorker never
// outlives what it uses.
struct WorkerState {
    std::mutex Mutex;
    std::condition_variable Cv;
    std::condition_variable FinishedCv;
    std::deque<PlaybackEventArgs> Queue;
    bool Running = false;
    bool Finished = true;
};

void EventWorkerThreadProc(std::shared_ptr<WorkerState> s)
{
    std::unique_lock lock(s->Mutex);
    while (s->Running) {
        // Wait for the next event (100 ms timeout to check the stop flag).
        s->Cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return !s->Queue.empty() || !s->Running; });
        if (!s->Running)
            break;
        if (s->Queue.empty())
            continue;

        PlaybackEventArgs args = std::move(s->Queue.front());
        s->Queue.pop_front();
        lock.unlock();
        try {
            const auto& handler = VTModule::PlaybackEvent;
            if (handler)
                handler(args);
        } catch (...) {
            // C#: Debug.WriteLine("PlaybackEvent handler error") and go on.
        }
        lock.lock();
    }
    s->Finished = true;
    s->FinishedCv.notify_all();
}

struct EventWorker {
    std::mutex ControlMutex;
    std::shared_ptr<WorkerState> State = std::make_shared<WorkerState>();
    std::thread Thread;
    std::atomic<bool> Started{false};

    ~EventWorker() { Stop(); }

    void Start()
    {
        std::lock_guard control(ControlMutex);
        Started = true;
        if (Thread.joinable())
            return;
        {
            std::lock_guard lock(State->Mutex);
            State->Running = true;
            State->Finished = false;
        }
        Thread = std::thread(EventWorkerThreadProc, State);
    }

    void Stop()
    {
        std::lock_guard control(ControlMutex);
        if (!Thread.joinable())
            return;

        bool finished;
        {
            std::unique_lock lock(State->Mutex);
            State->Running = false;
            State->Cv.notify_all();
            if (Thread.get_id() == std::this_thread::get_id())
                finished = false;  // called from a PlaybackEvent handler
            else
                finished = State->FinishedCv.wait_for(lock, std::chrono::milliseconds(1000), [&] { return State->Finished; });
        }

        if (finished)
            Thread.join();
        else
            Thread.detach();  // still in a handler: let it go, it holds its own State
    }
};

EventWorker& Worker()
{
    static EventWorker worker;
    return worker;
}

} // namespace

void VTModule::StartEventWorker()
{
    Worker().Start();
}

void VTModule::StopEventWorker()
{
    Worker().Stop();
}

void VTModule::QueuePlaybackEvent(int chipIndex, const SoundChip& soundChip, const vt::PlayArgs& playArgs)
{
    // Check if anyone is listening first (fast check)
    if (!PlaybackEvent)
        return;

    EventWorker& worker = Worker();
    if (!worker.Started.load(std::memory_order_relaxed))
        worker.Start();

    PlaybackEventArgs args(chipIndex, soundChip, playArgs);

    WorkerState& s = *worker.State;
    {
        std::lock_guard lock(s.Mutex);
        if (s.Queue.size() >= BoundedCapacity)
            return;  // queue full: drop the event (the audio thread never blocks)
        s.Queue.push_back(std::move(args));
    }
    s.Cv.notify_one();
}

} // namespace vt

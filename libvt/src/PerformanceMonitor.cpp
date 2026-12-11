// libvt: port of LibVT/PerformanceMonitor.cs.

#include "vt/PerformanceMonitor.h"

#include "vt/AppEvents.h"
#include "vt/Helpers.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>

namespace vt {

namespace {

constexpr size_t MaxSamples = 30;

struct State {
    std::mutex Mutex;
    std::deque<int64_t> FrameTimes;
    std::chrono::steady_clock::time_point Start = std::chrono::steady_clock::now();
    int64_t LastFrame = 0;
};

State& GetState()
{
    static State state;
    return state;
}

} // namespace

void PerformanceMonitor::Frame()
{
    State& s = GetState();
    int64_t avg;
    {
        std::lock_guard lock(s.Mutex);
        const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s.Start).count();
        const int64_t delta = now - s.LastFrame;
        s.LastFrame = now;

        s.FrameTimes.push_back(delta);
        if (s.FrameTimes.size() > MaxSamples)
            s.FrameTimes.pop_front();

        // (long)Queue.Average(): the mean as a double, truncated.
        double sum = 0;
        for (int64_t t : s.FrameTimes)
            sum += static_cast<double>(t);
        avg = s.FrameTimes.empty() ? 0 : static_cast<int64_t>(sum / static_cast<double>(s.FrameTimes.size()));
    }

    AppEvents::PostEvent(EventType::UpdatePerformanceStats, Helpers::FormatDec(avg, 3) + " ms");
}

} // namespace vt

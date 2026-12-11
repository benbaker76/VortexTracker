// libvt: frame time monitor (port of LibVT/PerformanceMonitor.cs).
#pragma once

namespace vt {

class PerformanceMonitor {
public:
    // Records a frame and posts EventType::UpdatePerformanceStats with the
    // average of the last 30 frame times, as a string "NNN ms".
    static void Frame();
};

} // namespace vt

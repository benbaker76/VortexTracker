// A serial port: enough to stream bytes to a USB CDC device (the YM2149Fx3
// register player) or an FTDI-style adapter. SDL has no serial API.
//
//   Windows  CreateFileA("\\.\COMn") + SetCommState; ports from QueryDosDevice
//   Linux    termios on /dev/ttyACM*, /dev/ttyUSB*; any baud (termios2)
//   macOS    termios on /dev/cu.*; any baud (IOSSIOSPEED)
//   Web      none yet (Web Serial would need an async JS bridge: future work)
//
// Not thread-safe: one owner opens, writes and closes (HardwareOut does all
// three under its own lock). Write blocks for at most its timeout; it never
// waits on a device that has stopped reading for longer than that.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace serial {

struct PortInfo {
    std::string name;         // what Open takes: "COM3", "/dev/ttyACM0", "/dev/cu.usbmodem1101"
    std::string description;  // USB product name when the OS tells it cheaply, else empty

    // For a settings list: "COM3" or "/dev/ttyACM0 (YM2149Fx3)".
    std::string Label() const { return description.empty() ? name : name + " (" + description + ")"; }
};

class SerialPort {
public:
    SerialPort() = default;
    ~SerialPort() { Close(); }
    SerialPort(const SerialPort&) = delete;
    SerialPort& operator=(const SerialPort&) = delete;

    // The serial ports present now, sorted by name. Empty on the web.
    static std::vector<PortInfo> List();

    // 8N1, no flow control, DTR and RTS raised (Arduino-style CDC devices
    // want DTR). false and LastError() when it won't open or the baud rate
    // is refused. Opening an open port closes it first.
    bool Open(const std::string& name, int baud);
    void Close();
    bool IsOpen() const;
    const std::string& Name() const { return name_; }
    const std::string& LastError() const { return lastError_; }

    // Writes all of `data`, waiting at most `timeoutMs` in total for the
    // device to take it. false on error or timeout (part of it may have gone
    // out); the port stays open.
    bool Write(const uint8_t* data, size_t size, int timeoutMs = 100);

private:
#if defined(_WIN32)
    void* handle_ = nullptr;  // HANDLE, INVALID_HANDLE_VALUE kept as nullptr
#elif !defined(__EMSCRIPTEN__)
    int fd_ = -1;
#endif
    std::string name_;
    std::string lastError_;
};

} // namespace serial

#include "serial/SerialPort.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstdlib>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__EMSCRIPTEN__)
// no serial ports
#else
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <IOKit/serial/ioss.h>  // IOSSIOSPEED: any baud rate
#endif
#endif

namespace serial {

#if !defined(__EMSCRIPTEN__)
namespace {

void sortPorts(std::vector<PortInfo>& ports)
{
    // COM2 before COM10, ttyACM2 before ttyACM10
    auto key = [](const std::string& s) {
        size_t digits = s.size();
        while (digits > 0 && s[digits - 1] >= '0' && s[digits - 1] <= '9')
            digits--;
        const std::string prefix = s.substr(0, digits);
        const long number = digits < s.size() ? std::strtol(s.c_str() + digits, nullptr, 10) : -1;  // (no throw)
        return std::make_pair(prefix, number);
    };
    std::sort(ports.begin(), ports.end(), [&](const PortInfo& a, const PortInfo& b) { return key(a.name) < key(b.name); });
}

} // namespace
#endif

// ===========================================================================
#if defined(_WIN32)

std::vector<PortInfo> SerialPort::List()
{
    // Every DOS device name; the COM ports are the ones called COMn. (Friendly
    // names would need SetupAPI; the COM number is what users know.)
    std::vector<char> names(1 << 16);
    DWORD length = 0;
    for (int attempt = 0; attempt < 4; attempt++) {
        length = QueryDosDeviceA(nullptr, names.data(), static_cast<DWORD>(names.size()));
        if (length != 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            break;
        names.resize(names.size() * 2);
    }

    std::vector<PortInfo> ports;
    for (const char* p = names.data(); length != 0 && *p && p < names.data() + length; p += std::strlen(p) + 1) {
        const std::string name = p;
        if (name.size() > 3 && name.compare(0, 3, "COM") == 0 &&
            std::all_of(name.begin() + 3, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
            ports.push_back({name, {}});
    }
    sortPorts(ports);
    return ports;
}

bool SerialPort::IsOpen() const { return handle_ != nullptr; }

bool SerialPort::Open(const std::string& name, int baud)
{
    Close();
    lastError_.clear();

    // "\\.\COM10": COM ports above 9 only open with the device prefix
    const std::string path = name.rfind("\\\\.\\", 0) == 0 ? name : "\\\\.\\" + name;
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        lastError_ = "Can't open " + name + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }

    DCB dcb{};
    dcb.DCBlength = sizeof dcb;
    if (!GetCommState(h, &dcb)) {
        lastError_ = "Can't read the settings of " + name;
        CloseHandle(h);
        return false;
    }
    dcb.BaudRate = static_cast<DWORD>(baud);
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fErrorChar = FALSE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(h, &dcb)) {
        lastError_ = name + " refused " + std::to_string(baud) + " baud";
        CloseHandle(h);
        return false;
    }

    // Reads return at once (nothing is read); writes give up after a while.
    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = MAXDWORD;
    timeouts.WriteTotalTimeoutConstant = 100;
    SetCommTimeouts(h, &timeouts);
    PurgeComm(h, PURGE_TXCLEAR | PURGE_RXCLEAR);

    handle_ = h;
    name_ = name;
    return true;
}

void SerialPort::Close()
{
    if (handle_) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
    name_.clear();
}

bool SerialPort::Write(const uint8_t* data, size_t size, int timeoutMs)
{
    if (!handle_)
        return false;
    HANDLE h = static_cast<HANDLE>(handle_);
    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = MAXDWORD;
    timeouts.WriteTotalTimeoutConstant = static_cast<DWORD>(std::max(timeoutMs, 1));
    SetCommTimeouts(h, &timeouts);

    DWORD written = 0;
    if (!WriteFile(h, data, static_cast<DWORD>(size), &written, nullptr)) {
        lastError_ = "Write to " + name_ + " failed (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (written != size) {
        lastError_ = "Write to " + name_ + " timed out";
        return false;
    }
    return true;
}

// ===========================================================================
#elif defined(__EMSCRIPTEN__)

// Web Serial (navigator.serial) needs a user gesture to pick a port and is
// asynchronous: a JS bridge for later.
std::vector<PortInfo> SerialPort::List() { return {}; }
bool SerialPort::IsOpen() const { return false; }
bool SerialPort::Open(const std::string& name, int)
{
    lastError_ = "Serial ports are not available in the browser yet";
    return false;
}
void SerialPort::Close() { name_.clear(); }
bool SerialPort::Write(const uint8_t*, size_t, int) { return false; }

// ===========================================================================
#else // POSIX

namespace {

bool isSerialName(const std::string& n)
{
#if defined(__APPLE__)
    // call-out devices: opening them doesn't wait for carrier
    return n.rfind("cu.", 0) == 0 && n.find("Bluetooth-Incoming-Port") == std::string::npos;
#else
    return n.rfind("ttyACM", 0) == 0 || n.rfind("ttyUSB", 0) == 0;
#endif
}

std::string readLine(const std::string& path)
{
    std::ifstream f(path);
    std::string s;
    std::getline(f, s);
    return s;
}

std::string usbProduct(const std::string& dev)
{
#if defined(__linux__)
    // /sys/class/tty/ttyACM0/device is the USB interface; its parent is the
    // USB device, which has the product string.
    std::string p = readLine("/sys/class/tty/" + dev + "/device/../product");
    if (p.empty())
        p = readLine("/sys/class/tty/" + dev + "/device/../../product");  // ttyUSB: one level deeper
    return p;
#else
    return {};
#endif
}

#if defined(__linux__)
speed_t standardSpeed(int baud)
{
    switch (baud) {
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    case 230400: return B230400;
#ifdef B460800
    case 460800: return B460800;
#endif
#ifdef B500000
    case 500000: return B500000;
#endif
#ifdef B921600
    case 921600: return B921600;
#endif
#ifdef B1000000
    case 1000000: return B1000000;
#endif
#ifdef B1500000
    case 1500000: return B1500000;
#endif
#ifdef B2000000
    case 2000000: return B2000000;
#endif
#ifdef B3000000
    case 3000000: return B3000000;
#endif
#ifdef B4000000
    case 4000000: return B4000000;
#endif
    default: return 0;
    }
}

// Any other rate: the kernel's termios2 with BOTHER. <asm/termbits.h> can't
// be included next to <termios.h>, so its layout is spelled out; only for
// the architectures where it is known (NCCS 19).
#if defined(TCGETS2) && defined(TCSETS2) && \
    (defined(__x86_64__) || defined(__i386__) || defined(__aarch64__) || defined(__arm__) || defined(__riscv))
#define VT_HAVE_TERMIOS2 1
struct termios2 {  // the name TCGETS2 refers to
    tcflag_t c_iflag, c_oflag, c_cflag, c_lflag;
    cc_t c_line;
    cc_t c_cc[19];
    speed_t c_ispeed, c_ospeed;
};
constexpr tcflag_t KernelCBAUD = 0010017;
constexpr tcflag_t KernelBOTHER = 0010000;

bool setCustomSpeed(int fd, int baud)
{
    termios2 t{};
    if (ioctl(fd, TCGETS2, &t) != 0)
        return false;
    t.c_cflag &= ~KernelCBAUD;
    t.c_cflag |= KernelBOTHER;
    t.c_ispeed = t.c_ospeed = static_cast<speed_t>(baud);
    return ioctl(fd, TCSETS2, &t) == 0;
}
#endif
#endif // __linux__

} // namespace

std::vector<PortInfo> SerialPort::List()
{
    std::vector<PortInfo> ports;
    if (DIR* dir = opendir("/dev")) {
        while (dirent* e = readdir(dir)) {
            const std::string n = e->d_name;
            if (isSerialName(n))
                ports.push_back({"/dev/" + n, usbProduct(n)});
        }
        closedir(dir);
    }
    sortPorts(ports);
    return ports;
}

bool SerialPort::IsOpen() const { return fd_ >= 0; }

bool SerialPort::Open(const std::string& name, int baud)
{
    Close();
    lastError_.clear();

    const int fd = ::open(name.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        lastError_ = "Can't open " + name + ": " + std::strerror(errno);
        return false;
    }

    termios t{};
    if (tcgetattr(fd, &t) != 0) {
        lastError_ = name + " is not a serial port: " + std::strerror(errno);
        ::close(fd);
        return false;
    }
    cfmakeraw(&t);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cflag &= ~(CSTOPB | PARENB | CSIZE);
    t.c_cflag |= CS8;
#ifdef CRTSCTS
    t.c_cflag &= ~CRTSCTS;
#endif
    t.c_iflag &= ~(IXON | IXOFF | IXANY);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;

    bool speedSet = false;
#if defined(__linux__)
    if (const speed_t s = standardSpeed(baud)) {
        cfsetispeed(&t, s);
        cfsetospeed(&t, s);
        speedSet = tcsetattr(fd, TCSANOW, &t) == 0;
    } else {
#if defined(VT_HAVE_TERMIOS2)
        speedSet = tcsetattr(fd, TCSANOW, &t) == 0 && setCustomSpeed(fd, baud);
#endif
    }
#elif defined(__APPLE__)
    // Set the rest with a standard rate, then the real one with IOSSIOSPEED.
    cfsetispeed(&t, B9600);
    cfsetospeed(&t, B9600);
    if (tcsetattr(fd, TCSANOW, &t) == 0) {
        speed_t s = static_cast<speed_t>(baud);
        speedSet = ioctl(fd, IOSSIOSPEED, &s) == 0;
    }
#else
    // the BSDs: speed_t is the rate itself
    cfsetspeed(&t, static_cast<speed_t>(baud));
    speedSet = tcsetattr(fd, TCSANOW, &t) == 0;
#endif
    if (!speedSet) {
        lastError_ = name + " refused " + std::to_string(baud) + " baud";
        ::close(fd);
        return false;
    }

    // raise DTR and RTS (the defaults, but a previous user may have dropped them)
    int lines = TIOCM_DTR | TIOCM_RTS;
    ioctl(fd, TIOCMBIS, &lines);
    tcflush(fd, TCIOFLUSH);

    fd_ = fd;
    name_ = name;
    return true;
}

void SerialPort::Close()
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    name_.clear();
}

bool SerialPort::Write(const uint8_t* data, size_t size, int timeoutMs)
{
    if (fd_ < 0)
        return false;
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(timeoutMs, 0));
    size_t done = 0;
    while (done < size) {
        const ssize_t n = ::write(fd_, data + done, size - done);
        if (n > 0) {
            done += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            lastError_ = "Write to " + name_ + " failed: " + std::strerror(errno);
            return false;
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0) {
            lastError_ = "Write to " + name_ + " timed out";
            return false;
        }
        pollfd p{fd_, POLLOUT, 0};
        poll(&p, 1, static_cast<int>(left));
    }
    return true;
}

#endif

} // namespace serial

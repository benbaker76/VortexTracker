// YmPlayer's serial link, replaceable for the tests (YmPlayer.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ymplayer {

class Link {
public:
    virtual ~Link() = default;
    // The ports present: name (what Open takes) and a label for the list.
    virtual std::vector<std::pair<std::string, std::string>> List() = 0;
    virtual bool Open(const std::string& name, int baud, std::string& error) = 0;
    virtual void Close() = 0;
    // Called from the plugin's send thread only, between Open and Close.
    virtual bool Write(const uint8_t* data, size_t size) = 0;
};

// The link new instances get (default: a serial::SerialPort). Tests only.
void SetLinkFactory(std::function<std::unique_ptr<Link>()> factory);

} // namespace ymplayer

#pragma once

// Boost.Asio implementation of the same UDP multicast transport interface as
// udp_multicast.hpp. It is selected at build time when Boost is available (see
// CMakeLists.txt and the OME_USE_ASIO define). Boost's headers are kept entirely
// inside the .cpp via the pImpl idiom, so including this header does NOT require
// Boost -- only building asio_udp_multicast.cpp does.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace ome::net {

class AsioMulticastSender {
public:
    AsioMulticastSender(const std::string& group, std::uint16_t port);
    ~AsioMulticastSender();
    AsioMulticastSender(const AsioMulticastSender&)            = delete;
    AsioMulticastSender& operator=(const AsioMulticastSender&) = delete;

    bool ok() const;
    bool send(const std::uint8_t* data, std::size_t len);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class AsioMulticastReceiver {
public:
    AsioMulticastReceiver(const std::string& group, std::uint16_t port);
    ~AsioMulticastReceiver();
    AsioMulticastReceiver(const AsioMulticastReceiver&)            = delete;
    AsioMulticastReceiver& operator=(const AsioMulticastReceiver&) = delete;

    bool ok() const;
    int  recv(std::uint8_t* buf, std::size_t buf_len, int timeout_ms);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ome::net

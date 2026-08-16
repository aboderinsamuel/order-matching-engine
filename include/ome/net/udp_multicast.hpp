#pragma once

// Minimal blocking UDP multicast sender/receiver (Winsock2 on Windows, BSD sockets
// elsewhere). This is the real network transport; the deterministic gap-recovery
// logic in ome::mold is tested independently of it.

#include <cstddef>
#include <cstdint>
#include <string>

namespace ome::net {

class UdpMulticastSender {
public:
    UdpMulticastSender(const std::string& group, std::uint16_t port);
    ~UdpMulticastSender();
    UdpMulticastSender(const UdpMulticastSender&)            = delete;
    UdpMulticastSender& operator=(const UdpMulticastSender&) = delete;

    bool ok() const { return fd_ != -1; }
    bool send(const std::uint8_t* data, std::size_t len);

private:
    std::intptr_t fd_;
    std::string   group_;
    std::uint16_t port_;
};

class UdpMulticastReceiver {
public:
    UdpMulticastReceiver(const std::string& group, std::uint16_t port);
    ~UdpMulticastReceiver();
    UdpMulticastReceiver(const UdpMulticastReceiver&)            = delete;
    UdpMulticastReceiver& operator=(const UdpMulticastReceiver&) = delete;

    bool ok() const { return fd_ != -1; }

    // Receive one datagram, waiting up to timeout_ms. Returns the byte count,
    // 0 on timeout, or -1 on error.
    int recv(std::uint8_t* buf, std::size_t buf_len, int timeout_ms);

private:
    std::intptr_t fd_;
};

} // namespace ome::net

#include "ome/net/asio_udp_multicast.hpp"

#include <boost/asio.hpp>

#include <chrono>

namespace ome::net {

namespace asio = boost::asio;
using udp = asio::ip::udp;

// ---- sender ---------------------------------------------------------------

struct AsioMulticastSender::Impl {
    asio::io_context io;
    udp::socket      socket{io};
    udp::endpoint    dest;
    bool             ok = false;

    Impl(const std::string& group, std::uint16_t port) {
        boost::system::error_code ec;
        const asio::ip::address addr = asio::ip::make_address(group, ec);
        if (ec) return;
        dest = udp::endpoint(addr, port);
        socket.open(udp::v4(), ec);
        if (ec) return;
        socket.set_option(asio::ip::multicast::enable_loopback(true), ec);
        socket.set_option(asio::ip::multicast::hops(1), ec);
        ok = true;
    }
};

AsioMulticastSender::AsioMulticastSender(const std::string& group, std::uint16_t port)
    : impl_(std::make_unique<Impl>(group, port)) {}

AsioMulticastSender::~AsioMulticastSender() = default;

bool AsioMulticastSender::ok() const { return impl_->ok; }

bool AsioMulticastSender::send(const std::uint8_t* data, std::size_t len) {
    if (!impl_->ok) return false;
    boost::system::error_code ec;
    const std::size_t n = impl_->socket.send_to(asio::buffer(data, len), impl_->dest, 0, ec);
    return !ec && n == len;
}

// ---- receiver -------------------------------------------------------------

struct AsioMulticastReceiver::Impl {
    asio::io_context io;
    udp::socket      socket{io};
    udp::endpoint    from;
    bool             ok = false;

    Impl(const std::string& group, std::uint16_t port) {
        boost::system::error_code ec;
        const asio::ip::address group_addr = asio::ip::make_address(group, ec);
        if (ec) return;
        socket.open(udp::v4(), ec);
        if (ec) return;
        socket.set_option(udp::socket::reuse_address(true), ec);
        socket.bind(udp::endpoint(asio::ip::address_v4::any(), port), ec);
        if (ec) return;
        socket.set_option(asio::ip::multicast::join_group(group_addr), ec);
        if (ec) return;
        ok = true;
    }
};

AsioMulticastReceiver::AsioMulticastReceiver(const std::string& group, std::uint16_t port)
    : impl_(std::make_unique<Impl>(group, port)) {}

AsioMulticastReceiver::~AsioMulticastReceiver() = default;

bool AsioMulticastReceiver::ok() const { return impl_->ok; }

int AsioMulticastReceiver::recv(std::uint8_t* buf, std::size_t buf_len, int timeout_ms) {
    if (!impl_->ok) return -1;

    impl_->io.restart();                 // io_context is single-shot per run cycle
    bool                      done = false;
    boost::system::error_code rec_ec;
    std::size_t               n = 0;

    // One asynchronous read, then run the event loop for at most timeout_ms. This
    // gives the same "blocking with timeout" contract as the raw recv(), which a
    // plain blocking receive_from() cannot express.
    impl_->socket.async_receive_from(
        asio::buffer(buf, buf_len), impl_->from,
        [&](const boost::system::error_code& ec, std::size_t bytes) {
            done   = true;
            rec_ec = ec;
            n      = bytes;
        });

    impl_->io.run_for(std::chrono::milliseconds(timeout_ms));

    if (!done) {                         // timed out: cancel the pending read
        impl_->socket.cancel();
        impl_->io.run();                 // drain the now-aborted handler
        return 0;
    }
    if (rec_ec) return -1;
    return static_cast<int>(n);
}

} // namespace ome::net

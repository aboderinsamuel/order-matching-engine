// End-to-end demo over REAL UDP multicast on localhost.
//
// A sender multicasts an ITCH session and deliberately drops some packets; a
// gap-detecting receiver reconstructs the order book, recovering the dropped
// packets by retransmission. The live feed is real UDP multicast; retransmission
// is served from the in-process store, which stands in for a MoldUDP64 request
// server (a fully networked build would give it its own request socket).

#include "ome/mold/mold.hpp"
#include "ome/mold/sequencer.hpp"
#include "ome/itch/parser.hpp"
#include "ome/itch/book_reconstructor.hpp"
#ifdef OME_USE_ASIO
#include "ome/net/asio_udp_multicast.hpp"
#else
#include "ome/net/udp_multicast.hpp"
#endif
#include "itch_builder.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace ome;
using namespace ome::mold;
using namespace ome::net;
namespace itch = ome::itch;

// The transport is chosen at build time: Boost.Asio when the project is built
// with Boost (OME_USE_ASIO is defined by CMake), otherwise the raw-socket one.
// Both expose the identical ok()/send()/recv() interface, so nothing below cares.
#ifdef OME_USE_ASIO
using Receiver = ome::net::AsioMulticastReceiver;
using Sender   = ome::net::AsioMulticastSender;
#else
using Receiver = ome::net::UdpMulticastReceiver;
using Sender   = ome::net::UdpMulticastSender;
#endif

int main() {
    const std::string                group = "239.255.0.1";
    const std::uint16_t              port  = 30001;
    const std::array<char, SESSION_SIZE> session{{'D','E','M','O',' ',' ',' ',' ',' ',' '}};

    // Session: build a book, trade part of it, delete an order.
    const std::vector<std::vector<std::uint8_t>> msgs = {
        itch_add(1, 1, 'B', 100, "AAPL", 150).bytes,
        itch_add(1, 2, 'S', 200, "AAPL", 151).bytes,
        itch_add(1, 3, 'B', 300, "AAPL", 149).bytes,
        itch_executed(1, 2, 50, 900).bytes,     // ask ref2: 200 -> 150
        itch_delete(1, 1).bytes,                 // remove bid ref1
    };

    RetransmitStore store(session, 1);
    for (const auto& m : msgs) store.append(m);

    itch::BookReconstructor rebuilt(1, 100000);
    MoldClient client(1,
        [&](std::uint64_t, const std::uint8_t* d, std::size_t n) {
            if (auto msg = itch::decode(d, n)) rebuilt.apply(*msg);
        },
        store);

    std::atomic<bool> stop{false};
    std::atomic<int>  received{0};

    std::thread rx([&] {
        Receiver r(group, port);
        if (!r.ok()) { std::cerr << "[rx] could not join multicast group\n"; return; }
        std::uint8_t buf[2048];
        while (!stop.load()) {
            const int n = r.recv(buf, sizeof(buf), 200);
            if (n <= 0) continue;                 // timeout or error
            if (auto p = decode_packet(buf, static_cast<std::size_t>(n))) {
                ++received;
                client.on_live_packet(*p);        // detects + fills gaps inline
            }
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // let rx join

    Sender s(group, port);
    if (!s.ok()) { std::cerr << "[tx] could not open sender\n"; stop = true; rx.join(); return 1; }

    const std::vector<std::uint64_t> drop = {2, 4};   // packets "lost" in transit
    for (std::uint64_t seq = 1; seq <= msgs.size(); ++seq) {
        bool dropped = false;
        for (auto d : drop) if (d == seq) dropped = true;
        if (dropped) { std::cout << "[tx] seq " << seq << " DROPPED\n"; continue; }
        const auto bytes = encode_packet(session, seq, {msgs[seq - 1]});
        s.send(bytes.data(), bytes.size());
        std::cout << "[tx] seq " << seq << " sent\n";
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // let rx settle
    stop = true;
    rx.join();

    std::cout << "\nlive packets received: " << received.load()
              << "   retransmit requests: " << client.retransmit_requests() << "\n";

    const OrderBook* b = rebuilt.book(1);
    if (!b) { std::cout << "no book reconstructed (no packets received?)\n"; return 3; }

    auto show = [](std::optional<Price> p) { return p ? std::to_string(*p) : std::string("(none)"); };
    std::cout << "reconstructed AAPL book:\n"
              << "  best bid = " << show(b->best_bid())
              << "   best ask = " << show(b->best_ask())
              << "   resting orders = " << b->size() << "\n";

    const bool ok = b->best_bid() == 149 && b->best_ask() == 151 && b->size() == 2;
    std::cout << (ok ? "OK: book matches the loss-free result despite dropped packets.\n"
                     : "MISMATCH: not what a loss-free feed would produce.\n");
    return ok ? 0 : 2;
}

// Tests for the MoldUDP64 transport: packet framing, gap detection, in-order
// delivery, and retransmission-driven recovery. The final test injects packet
// loss into a full ITCH session and proves the reconstructed book is identical to
// a loss-free reference -- i.e. packet loss does not silently corrupt the book.

#include "ome/mold/mold.hpp"
#include "ome/mold/sequencer.hpp"
#include "ome/itch/parser.hpp"
#include "ome/itch/book_reconstructor.hpp"
#include "itch_builder.hpp"
#include "test_harness.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

using namespace ome;
using namespace ome::mold;
namespace itch = ome::itch;

namespace {

const std::array<char, SESSION_SIZE> kSession{{'S','E','S','S','0','1',' ',' ',' ',' '}};

// One live packet carrying a single message body at `seq`.
Packet one_message_packet(std::uint64_t seq, std::vector<std::uint8_t> body) {
    std::vector<std::vector<std::uint8_t>> one = {std::move(body)};
    const auto bytes = encode_packet(kSession, seq, one);
    return *decode_packet(bytes.data(), bytes.size());
}

// 1. A packet round-trips through encode/decode unchanged.
void test_encode_decode_roundtrip() {
    std::vector<std::vector<std::uint8_t>> msgs = {{1, 2, 3}, {9, 9}, {7}};
    const auto bytes = encode_packet(kSession, 42, msgs);

    auto p = decode_packet(bytes.data(), bytes.size());
    CHECK(p.has_value());
    if (p) {
        CHECK_EQ(p->header.sequence, std::uint64_t{42});
        CHECK_EQ(p->header.message_count, std::uint16_t{3});
        CHECK(p->header.session == kSession);
        CHECK_EQ(p->messages.size(), std::size_t{3});
        CHECK(p->messages[0] == std::vector<std::uint8_t>({1, 2, 3}));
        CHECK(p->messages[2] == std::vector<std::uint8_t>({7}));
    }
}

// 2. A truncated packet body is rejected rather than over-read.
void test_decode_truncated_rejected() {
    std::vector<std::vector<std::uint8_t>> msgs = {{1, 2, 3, 4}};
    auto bytes = encode_packet(kSession, 1, msgs);
    bytes.resize(bytes.size() - 2);   // chop the tail of the message body
    CHECK(!decode_packet(bytes.data(), bytes.size()).has_value());
}

// 3. A contiguous packet delivers all its messages in order, no gap.
void test_sequencer_in_order() {
    std::vector<std::uint64_t> got;
    MoldSequencer s(1, [&](std::uint64_t seq, const std::uint8_t*, std::size_t) { got.push_back(seq); });
    s.on_packet(1, {{10}, {11}, {12}});   // sequences 1, 2, 3

    CHECK(!s.has_gap());
    CHECK_EQ(s.expected_sequence(), std::uint64_t{4});
    CHECK_EQ(got.size(), std::size_t{3});
    CHECK_EQ(got[0], std::uint64_t{1});
    CHECK_EQ(got[2], std::uint64_t{3});
}

// 4. A missing packet is detected as a gap and stalls delivery at the hole.
void test_sequencer_detects_gap() {
    std::vector<std::uint64_t> got;
    MoldSequencer s(1, [&](std::uint64_t seq, const std::uint8_t*, std::size_t) { got.push_back(seq); });
    s.on_packet(1, {{0}, {0}});    // seq 1, 2 delivered
    s.on_packet(5, {{0}, {0}});    // seq 5, 6 buffered -> gap [3, 4]

    CHECK(s.has_gap());
    const auto g = s.gap();
    CHECK_EQ(g.from, std::uint64_t{3});
    CHECK_EQ(g.count, std::uint64_t{2});
    CHECK_EQ(s.expected_sequence(), std::uint64_t{3});   // stuck at the hole
    CHECK_EQ(got.size(), std::size_t{2});                // only 1, 2 delivered
}

// 5. Out-of-order (but complete) packets are buffered, then drained in order.
void test_sequencer_reordering() {
    std::vector<std::uint64_t> got;
    MoldSequencer s(1, [&](std::uint64_t seq, const std::uint8_t*, std::size_t) { got.push_back(seq); });
    s.on_packet(3, {{0}});         // arrives early -> buffered
    CHECK(s.has_gap());
    s.on_packet(1, {{0}, {0}});    // fills 1, 2 -> drains 1, 2, 3

    CHECK(!s.has_gap());
    CHECK_EQ(s.expected_sequence(), std::uint64_t{4});
    CHECK_EQ(got.size(), std::size_t{3});
    CHECK_EQ(got[0], std::uint64_t{1});
    CHECK_EQ(got[1], std::uint64_t{2});
    CHECK_EQ(got[2], std::uint64_t{3});
}

// 6. A duplicated packet delivers its messages only once.
void test_sequencer_ignores_duplicates() {
    std::vector<std::uint64_t> got;
    MoldSequencer s(1, [&](std::uint64_t seq, const std::uint8_t*, std::size_t) { got.push_back(seq); });
    s.on_packet(1, {{0}, {0}});
    s.on_packet(1, {{0}, {0}});    // duplicate

    CHECK_EQ(got.size(), std::size_t{2});
    CHECK_EQ(s.expected_sequence(), std::uint64_t{3});
}

// 7. The client recovers dropped live packets by requesting retransmission.
void test_client_recovers_via_retransmit() {
    RetransmitStore store(kSession, 1);
    for (int i = 0; i < 6; ++i) store.append({static_cast<std::uint8_t>(100 + i)});   // seq 1..6

    std::vector<std::uint64_t> got;
    MoldClient client(1, [&](std::uint64_t seq, const std::uint8_t*, std::size_t) { got.push_back(seq); },
                      store);

    for (std::uint64_t seq = 1; seq <= 6; ++seq) {
        if (seq == 3 || seq == 4) continue;                 // these packets are "lost"
        client.on_live_packet(one_message_packet(seq, {static_cast<std::uint8_t>(100 + seq - 1)}));
    }

    CHECK(!client.sequencer().has_gap());
    CHECK_EQ(client.sequencer().expected_sequence(), std::uint64_t{7});
    CHECK_EQ(got.size(), std::size_t{6});
    bool ordered = true;
    for (std::size_t i = 0; i < got.size(); ++i)
        if (got[i] != i + 1) ordered = false;
    CHECK(ordered);
    CHECK(client.retransmit_requests() >= 1);
}

// 8. Recovery survives a lost *retransmission*: the gap simply persists until a
//    retransmit actually arrives (a real client re-NAKs on timeout).
void test_dropped_retransmit_then_recovers() {
    RetransmitStore store(kSession, 1);
    for (int i = 0; i < 5; ++i) store.append({static_cast<std::uint8_t>(i)});   // seq 1..5

    std::vector<std::uint64_t> got;
    MoldSequencer s(1, [&](std::uint64_t seq, const std::uint8_t*, std::size_t) { got.push_back(seq); });

    s.on_packet(1, {{0}});
    s.on_packet(2, {{0}});
    // seq 3 is lost; 4 and 5 arrive and buffer behind the hole.
    s.on_packet(4, {{0}});
    s.on_packet(5, {{0}});
    CHECK(s.has_gap());
    CHECK_EQ(s.gap().from, std::uint64_t{3});

    // First retransmit is also lost -> we simply don't feed it; the gap persists.
    CHECK(s.has_gap());
    CHECK_EQ(s.expected_sequence(), std::uint64_t{3});

    // On timeout the client re-requests; this time the retransmit arrives.
    const auto bytes = store.retransmit(3, 1);
    const auto rp    = decode_packet(bytes.data(), bytes.size());
    CHECK(rp.has_value());
    if (rp) s.on_packet(rp->header.sequence, rp->messages);

    CHECK(!s.has_gap());
    CHECK_EQ(s.expected_sequence(), std::uint64_t{6});
    CHECK_EQ(got.size(), std::size_t{5});
}

// 9. End-to-end: a lossy multicast of a full ITCH session reconstructs the exact
//    same book as a loss-free reference -- packet loss does not corrupt the book.
void test_end_to_end_recovers_book_despite_loss() {
    // The session's ITCH messages (AAPL, stock locate 1).
    const std::vector<std::vector<std::uint8_t>> msgs = {
        itch_add(1, 1, 'B', 100, "AAPL", 150).bytes,
        itch_add(1, 2, 'S', 200, "AAPL", 151).bytes,
        itch_executed(1, 2, 50, 900).bytes,        // ask ref2: 200 -> 150
        itch_add(1, 3, 'B', 300, "AAPL", 149).bytes,
        itch_delete(1, 1).bytes,                    // remove bid ref1
    };

    // Authoritative log / retransmission server.
    RetransmitStore store(kSession, 1);
    for (const auto& m : msgs) store.append(m);

    // Reference book: apply every message directly, with no transport.
    itch::BookReconstructor reference(1, 100000);
    for (const auto& m : msgs)
        if (auto d = itch::decode(m.data(), m.size())) reference.apply(*d);

    // Transport path: reconstruct from a lossy multicast plus retransmission.
    itch::BookReconstructor rebuilt(1, 100000);
    MoldClient client(1,
        [&](std::uint64_t, const std::uint8_t* data, std::size_t len) {
            if (auto d = itch::decode(data, len)) rebuilt.apply(*d);
        },
        store);

    // One packet per message; sequences 2 and 4 are dropped in the live feed.
    const std::set<std::uint64_t> dropped = {2, 4};
    for (std::uint64_t seq = 1; seq <= 5; ++seq) {
        if (dropped.count(seq)) continue;
        client.on_live_packet(one_message_packet(seq, msgs[seq - 1]));
    }

    // The stream must end fully delivered, in order, having issued NAK(s).
    CHECK(!client.sequencer().has_gap());
    CHECK_EQ(client.sequencer().expected_sequence(), std::uint64_t{6});
    CHECK(client.retransmit_requests() >= 1);

    // The rebuilt book must match the loss-free reference exactly.
    const OrderBook* rb = rebuilt.book(1);
    const OrderBook* rf = reference.book(1);
    CHECK(rb != nullptr);
    CHECK(rf != nullptr);
    if (rb && rf) {
        CHECK(rb->best_bid() == rf->best_bid());
        CHECK(rb->best_ask() == rf->best_ask());
        CHECK_EQ(rb->size(), rf->size());
        CHECK_EQ(rb->quantity_at(Side::Buy, 149), rf->quantity_at(Side::Buy, 149));
        CHECK_EQ(rb->quantity_at(Side::Sell, 151), rf->quantity_at(Side::Sell, 151));
    }
    // And it matches the known final state.
    if (rb) {
        CHECK(rb->best_bid() == 149);
        CHECK(rb->best_ask() == 151);
        CHECK_EQ(rb->size(), std::size_t{2});
    }
}

} // namespace

int main() {
    run("encode_decode_roundtrip",            &test_encode_decode_roundtrip);
    run("decode_truncated_rejected",          &test_decode_truncated_rejected);
    run("sequencer_in_order",                 &test_sequencer_in_order);
    run("sequencer_detects_gap",              &test_sequencer_detects_gap);
    run("sequencer_reordering",               &test_sequencer_reordering);
    run("sequencer_ignores_duplicates",       &test_sequencer_ignores_duplicates);
    run("client_recovers_via_retransmit",     &test_client_recovers_via_retransmit);
    run("dropped_retransmit_then_recovers",   &test_dropped_retransmit_then_recovers);
    run("end_to_end_recovers_book_despite_loss", &test_end_to_end_recovers_book_despite_loss);

    return summarize();
}

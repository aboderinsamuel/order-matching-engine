// Unit tests for the ITCH 5.0 parser. We build message bytes by hand (big-endian,
// exactly as they appear on the wire) and check that decode() recovers the fields.

#include "ome/itch/parser.hpp"
#include "itch_builder.hpp"
#include "test_harness.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace ome;
using namespace ome::itch;

namespace {

// The byte builder is shared with the reconstruction tests (see itch_builder.hpp).
using Builder = ItchBuilder;

// A well-formed 36-byte Add Order ('A') for AAPL: buy 100 @ $150.35, ref 42.
Builder add_order_body() {
    Builder b;
    b.ch('A');
    b.be16(1);            // stock locate
    b.be16(0);            // tracking number
    b.be48(123456789);    // timestamp
    b.be64(42);           // order reference number
    b.ch('B');            // buy
    b.be32(100);          // shares
    b.sym("AAPL");        // stock
    b.be32(1503500);      // price = $150.3500
    return b;             // 36 bytes total
}

// 1. Add Order decodes every field, including the space-trimmed symbol.
void test_decode_add_order() {
    Builder b = add_order_body();
    auto msg = decode(b.bytes.data(), b.bytes.size());
    CHECK(msg.has_value());

    const AddOrder* a = msg ? std::get_if<AddOrder>(&*msg) : nullptr;
    CHECK(a != nullptr);
    if (a) {
        CHECK_EQ(a->order_ref, std::uint64_t{42});
        CHECK(a->side == Side::Buy);
        CHECK_EQ(a->shares, std::uint32_t{100});
        CHECK_EQ(a->price, std::uint32_t{1503500});
        CHECK_EQ(a->header.timestamp, std::uint64_t{123456789});
        CHECK_EQ(a->header.stock_locate, std::uint16_t{1});
        CHECK_EQ(to_symbol(a->stock), std::string("AAPL"));
        CHECK(!a->mpid.has_value());
    }
}

// 2. Add Order with MPID ('F') is the 'A' layout plus a 4-char attribution.
void test_decode_add_order_with_mpid() {
    Builder b = add_order_body();
    b.bytes[0] = static_cast<std::uint8_t>('F');   // retype as 'F'
    for (char c : std::string("NSDQ")) b.ch(c);    // append 4-byte MPID -> 40 bytes

    auto msg = decode(b.bytes.data(), b.bytes.size());
    const AddOrder* a = msg ? std::get_if<AddOrder>(&*msg) : nullptr;
    CHECK(a != nullptr);
    if (a) {
        CHECK(a->mpid.has_value());
        if (a->mpid) {
            const std::string mpid(a->mpid->data(), 4);
            CHECK_EQ(mpid, std::string("NSDQ"));
        }
    }
}

// 3. Order Delete ('D') carries just the order reference.
void test_decode_order_delete() {
    Builder b;
    b.ch('D'); b.be16(1); b.be16(0); b.be48(7); b.be64(42);   // 19 bytes
    auto msg = decode(b.bytes.data(), b.bytes.size());
    const OrderDelete* d = msg ? std::get_if<OrderDelete>(&*msg) : nullptr;
    CHECK(d != nullptr);
    if (d) CHECK_EQ(d->order_ref, std::uint64_t{42});
}

// 4. Order Executed ('E') carries executed shares and a match number.
void test_decode_order_executed() {
    Builder b;
    b.ch('E'); b.be16(1); b.be16(0); b.be48(9);
    b.be64(42); b.be32(30); b.be64(999);                      // 31 bytes
    auto msg = decode(b.bytes.data(), b.bytes.size());
    const OrderExecuted* e = msg ? std::get_if<OrderExecuted>(&*msg) : nullptr;
    CHECK(e != nullptr);
    if (e) {
        CHECK_EQ(e->order_ref, std::uint64_t{42});
        CHECK_EQ(e->executed_shares, std::uint32_t{30});
        CHECK_EQ(e->match_number, std::uint64_t{999});
    }
}

// 5. Order Replace ('U') carries the old ref, the new ref, and new shares/price.
void test_decode_order_replace() {
    Builder b;
    b.ch('U'); b.be16(1); b.be16(0); b.be48(11);
    b.be64(42); b.be64(43); b.be32(50); b.be32(1400000);      // 35 bytes
    auto msg = decode(b.bytes.data(), b.bytes.size());
    const OrderReplace* u = msg ? std::get_if<OrderReplace>(&*msg) : nullptr;
    CHECK(u != nullptr);
    if (u) {
        CHECK_EQ(u->original_order_ref, std::uint64_t{42});
        CHECK_EQ(u->new_order_ref, std::uint64_t{43});
        CHECK_EQ(u->shares, std::uint32_t{50});
        CHECK_EQ(u->price, std::uint32_t{1400000});
    }
}

// 6. An unknown type byte is rejected (nullopt), never guessed.
void test_unknown_type_rejected() {
    std::vector<std::uint8_t> buf(40, 0);
    buf[0] = static_cast<std::uint8_t>('Z');
    CHECK(!decode(buf.data(), buf.size()).has_value());
}

// 7. A known type whose body is too short is rejected rather than over-read.
void test_truncated_body_rejected() {
    Builder b = add_order_body();
    b.bytes.resize(20);   // 'A' needs 36
    CHECK(!decode(b.bytes.data(), b.bytes.size()).has_value());
}

// 8. A known-but-unmodeled type (here 'H') decodes to nullopt, not a crash.
void test_known_unmodeled_type_skipped() {
    std::vector<std::uint8_t> buf(message_length('H'), 0);
    buf[0] = static_cast<std::uint8_t>('H');
    CHECK(!decode(buf.data(), buf.size()).has_value());
}

// 9. for_each_message walks length-prefixed framing and skips unmodeled messages.
void test_for_each_message_stream() {
    Builder stream;
    auto append = [&](const Builder& body) {
        stream.be16(static_cast<std::uint16_t>(body.bytes.size()));
        stream.bytes.insert(stream.bytes.end(), body.bytes.begin(), body.bytes.end());
    };

    Builder a = add_order_body();                       // 'A', modeled
    Builder h; h.ch('H'); h.bytes.resize(25, 0);        // 'H', known but unmodeled
    Builder d; d.ch('D'); d.be16(1); d.be16(0); d.be48(7); d.be64(42);  // 'D', modeled
    append(a);
    append(h);
    append(d);

    int           count    = 0;
    std::uint64_t last_ref = 0;
    const std::size_t consumed = for_each_message(
        stream.bytes.data(), stream.bytes.size(),
        [&](const Message& m) {
            ++count;
            if (auto* del = std::get_if<OrderDelete>(&m)) last_ref = del->order_ref;
        });

    CHECK_EQ(consumed, stream.bytes.size());   // whole buffer consumed
    CHECK_EQ(count, 2);                         // 'A' and 'D' seen, 'H' skipped
    CHECK_EQ(last_ref, std::uint64_t{42});
}

// 10. A truncated final message stops the walk without over-reading.
void test_for_each_message_truncated_tail() {
    Builder stream;
    stream.be16(36);                 // claims a 36-byte 'A' ...
    stream.ch('A');
    stream.bytes.resize(stream.bytes.size() + 5, 0);   // ... but only 6 bytes follow

    int count = 0;
    const std::size_t consumed = for_each_message(
        stream.bytes.data(), stream.bytes.size(),
        [&](const Message&) { ++count; });

    CHECK_EQ(count, 0);        // nothing fully present
    CHECK_EQ(consumed, std::size_t{0});
}

} // namespace

int main() {
    run("decode_add_order",              &test_decode_add_order);
    run("decode_add_order_with_mpid",    &test_decode_add_order_with_mpid);
    run("decode_order_delete",           &test_decode_order_delete);
    run("decode_order_executed",         &test_decode_order_executed);
    run("decode_order_replace",          &test_decode_order_replace);
    run("unknown_type_rejected",         &test_unknown_type_rejected);
    run("truncated_body_rejected",       &test_truncated_body_rejected);
    run("known_unmodeled_type_skipped",  &test_known_unmodeled_type_skipped);
    run("for_each_message_stream",       &test_for_each_message_stream);
    run("for_each_message_truncated_tail", &test_for_each_message_truncated_tail);

    return summarize();
}

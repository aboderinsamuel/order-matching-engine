// Replay-style tests for ITCH book reconstruction. Each test builds a small
// session as length-prefixed ITCH bytes, replays it, and checks the rebuilt book.

#include "ome/itch/book_reconstructor.hpp"
#include "itch_builder.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <string>

using namespace ome;
using namespace ome::itch;

namespace {

constexpr std::uint16_t AAPL = 1;
constexpr std::uint16_t MSFT = 2;

BookReconstructor make_reconstructor() { return BookReconstructor(1, 100000); }

// Frame a list of message bodies into one length-prefixed stream.
ItchBuilder stream_of(std::initializer_list<ItchBuilder> bodies) {
    ItchBuilder s;
    for (const auto& b : bodies) s.framed(b);
    return s;
}

// 1. Add messages build a two-sided book.
void test_add_builds_book() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_add(AAPL, 2, 'S', 200, "AAPL", 151),
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b != nullptr);
    if (b) {
        CHECK(b->best_bid() == 150);
        CHECK(b->best_ask() == 151);
        CHECK_EQ(b->quantity_at(Side::Buy, 150), Quantity{100});
        CHECK_EQ(b->quantity_at(Side::Sell, 151), Quantity{200});
        CHECK_EQ(b->size(), std::size_t{2});
    }
    CHECK_EQ(r.live_order_count(), std::size_t{2});
}

// 2. A partial execution leaves the resting order with the remaining shares.
void test_execute_partial_keeps_order() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_executed(AAPL, 1, 30, 5001),
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b && b->best_bid() == 150);
    CHECK_EQ(b->quantity_at(Side::Buy, 150), Quantity{70});
    CHECK_EQ(r.live_order_count(), std::size_t{1});
}

// 3. Executions that sum to the full size remove the order and clear the book.
void test_execute_full_removes_order() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_executed(AAPL, 1, 40, 5001),
        itch_executed(AAPL, 1, 60, 5002),
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b && b->best_bid() == std::nullopt);
    CHECK_EQ(b->size(), std::size_t{0});
    CHECK_EQ(r.live_order_count(), std::size_t{0});
}

// 4. Order Cancel reduces the resting quantity without removing the order.
void test_cancel_reduces_quantity() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'S', 500, "AAPL", 200),
        itch_cancel(AAPL, 1, 300),
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b && b->best_ask() == 200);
    CHECK_EQ(b->quantity_at(Side::Sell, 200), Quantity{200});
    CHECK_EQ(r.live_order_count(), std::size_t{1});
}

// 5. Order Delete removes the order entirely.
void test_delete_removes_order() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_delete(AAPL, 1),
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b && b->best_bid() == std::nullopt);
    CHECK_EQ(b->size(), std::size_t{0});
    CHECK_EQ(r.live_order_count(), std::size_t{0});
}

// 6. Replace moves the order to a new ref/price, keeping the side the 'U' omits.
void test_replace_moves_order() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_replace(AAPL, 1, 2, 80, 149),   // ref1 -> ref2, 80 @ 149, still a buy
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b != nullptr);
    if (b) {
        CHECK(b->best_bid() == 149);                             // moved down a tick
        CHECK_EQ(b->quantity_at(Side::Buy, 149), Quantity{80});
        CHECK_EQ(b->quantity_at(Side::Buy, 150), Quantity{0});   // old level empty
        CHECK_EQ(b->size(), std::size_t{1});
    }
    CHECK_EQ(r.live_order_count(), std::size_t{1});
}

// 7. Same price in two symbols stays in two independent books.
void test_multi_symbol_isolation() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_add(MSFT, 2, 'B', 200, "MSFT", 150),   // same price, other symbol
        itch_delete(AAPL, 1),
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    CHECK_EQ(r.symbol_count(), std::size_t{2});
    const OrderBook* a = r.book(AAPL);
    const OrderBook* m = r.book(MSFT);
    CHECK(a && a->best_bid() == std::nullopt);                   // AAPL emptied
    CHECK(m && m->best_bid() == 150);                            // MSFT untouched
    CHECK_EQ(m->quantity_at(Side::Buy, 150), Quantity{200});
}

// 8. An event referencing an unknown order is ignored, never a crash.
void test_unknown_ref_ignored() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_executed(AAPL, 999, 10, 1),   // no Add ever created ref 999
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    CHECK_EQ(r.live_order_count(), std::size_t{0});
    CHECK(r.book(AAPL) == nullptr);         // no book was even created
}

// 9. A full mini-session: adds, an execution, a cancel, a replace, a delete.
void test_session_end_to_end() {
    auto r = make_reconstructor();
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_add(AAPL, 2, 'B', 200, "AAPL", 149),
        itch_add(AAPL, 3, 'S', 300, "AAPL", 151),
        itch_add(AAPL, 4, 'S', 100, "AAPL", 152),
        itch_executed(AAPL, 3, 120, 7001),    // ask ref3: 300 -> 180
        itch_cancel(AAPL, 2, 50),             // bid ref2: 200 -> 150
        itch_replace(AAPL, 1, 5, 100, 150),   // bid ref1 -> ref5, still 100 @ 150
        itch_delete(AAPL, 4),                 // ask ref4 removed
    });
    replay(s.bytes.data(), s.bytes.size(), r);

    const OrderBook* b = r.book(AAPL);
    CHECK(b != nullptr);
    if (b) {
        CHECK(b->best_bid() == 150);
        CHECK(b->best_ask() == 151);
        CHECK_EQ(b->quantity_at(Side::Buy, 150), Quantity{100});   // ref5
        CHECK_EQ(b->quantity_at(Side::Buy, 149), Quantity{150});   // ref2 after cancel
        CHECK_EQ(b->quantity_at(Side::Sell, 151), Quantity{180});  // ref3 after exec
        CHECK_EQ(b->quantity_at(Side::Sell, 152), Quantity{0});    // ref4 deleted
        CHECK_EQ(b->size(), std::size_t{3});
    }
    CHECK_EQ(r.live_order_count(), std::size_t{3});
}

// 10. Replay from an actual recorded-session file on disk (the real entry point).
void test_replay_from_file() {
    auto s = stream_of({
        itch_add(AAPL, 1, 'B', 100, "AAPL", 150),
        itch_add(AAPL, 2, 'S', 50, "AAPL", 152),
        itch_delete(AAPL, 1),
    });

    const std::string path = "replay_session.itch";
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(s.bytes.data()),
                  static_cast<std::streamsize>(s.bytes.size()));
    }

    auto r = make_reconstructor();
    const std::size_t consumed = replay_file(path, r);
    std::remove(path.c_str());

    CHECK_EQ(consumed, s.bytes.size());
    const OrderBook* b = r.book(AAPL);
    CHECK(b && b->best_bid() == std::nullopt);   // ref1 deleted
    CHECK(b && b->best_ask() == 152);
    CHECK_EQ(b->quantity_at(Side::Sell, 152), Quantity{50});
}

} // namespace

int main() {
    run("add_builds_book",            &test_add_builds_book);
    run("execute_partial_keeps_order", &test_execute_partial_keeps_order);
    run("execute_full_removes_order",  &test_execute_full_removes_order);
    run("cancel_reduces_quantity",     &test_cancel_reduces_quantity);
    run("delete_removes_order",        &test_delete_removes_order);
    run("replace_moves_order",         &test_replace_moves_order);
    run("multi_symbol_isolation",      &test_multi_symbol_isolation);
    run("unknown_ref_ignored",         &test_unknown_ref_ignored);
    run("session_end_to_end",          &test_session_end_to_end);
    run("replay_from_file",            &test_replay_from_file);

    return summarize();
}

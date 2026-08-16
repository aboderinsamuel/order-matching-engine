// Dependency-free unit tests for the matching engine.
//
// A tiny home-grown harness (CHECK / CHECK_EQ) keeps Phase 1 free of any
// external test framework -- it builds anywhere CLion's toolchain builds the
// library. `main` returns non-zero if any check fails, so CTest reports pass/fail.

#include "ome/order_book.hpp"
#include "test_harness.hpp"

#include <cstddef>

using namespace ome;

namespace {

// A generously sized ladder for tests: prices 1..1000 ticks.
OrderBook make_book() { return OrderBook(1, 1000); }

// 1. A resting order sets top of book and reports its quantity.
void test_resting_and_top_of_book() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Buy, 100, 10);

    CHECK(ob.best_bid() == 100);
    CHECK(ob.best_ask() == std::nullopt);
    CHECK_EQ(ob.quantity_at(Side::Buy, 100), Quantity{10});
    CHECK_EQ(ob.size(), std::size_t{1});
}

// 2. A buy below the best ask does not cross; both orders rest.
void test_no_cross() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 101, 5);
    auto trades = ob.add_limit_order(2, Side::Buy, 100, 5);

    CHECK(trades.empty());
    CHECK(ob.best_bid() == 100);
    CHECK(ob.best_ask() == 101);
    CHECK_EQ(ob.size(), std::size_t{2});
}

// 3. Exact cross fully fills both orders; the book empties.
void test_full_fill() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 5);
    auto trades = ob.add_limit_order(2, Side::Buy, 100, 5);

    CHECK_EQ(trades.size(), std::size_t{1});
    CHECK_EQ(trades[0].maker_id, OrderId{1});
    CHECK_EQ(trades[0].taker_id, OrderId{2});
    CHECK_EQ(trades[0].price, Price{100});
    CHECK_EQ(trades[0].qty, Quantity{5});
    CHECK_EQ(ob.size(), std::size_t{0});
    CHECK(ob.best_bid() == std::nullopt);
    CHECK(ob.best_ask() == std::nullopt);
}

// 4. A smaller aggressor partially fills a resting order; remainder stays.
void test_partial_fill_resting_remains() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 10);
    auto trades = ob.add_limit_order(2, Side::Buy, 100, 4);

    CHECK_EQ(trades.size(), std::size_t{1});
    CHECK_EQ(trades[0].qty, Quantity{4});
    CHECK_EQ(ob.quantity_at(Side::Sell, 100), Quantity{6});
    CHECK_EQ(ob.size(), std::size_t{1});
    CHECK(ob.best_ask() == 100);
}

// 5. A larger aggressor sweeps multiple levels, then rests its remainder.
void test_sweep_multiple_levels_then_rest() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 3);
    ob.add_limit_order(2, Side::Sell, 101, 3);
    auto trades = ob.add_limit_order(3, Side::Buy, 101, 10);

    CHECK_EQ(trades.size(), std::size_t{2});
    CHECK_EQ(trades[0].price, Price{100});   // cheapest ask filled first
    CHECK_EQ(trades[0].qty, Quantity{3});
    CHECK_EQ(trades[1].price, Price{101});
    CHECK_EQ(trades[1].qty, Quantity{3});
    CHECK(ob.best_ask() == std::nullopt);     // both asks consumed
    CHECK(ob.best_bid() == 101);              // 4 left over rests as a bid
    CHECK_EQ(ob.quantity_at(Side::Buy, 101), Quantity{4});
}

// 6. Time priority: at one price, the oldest resting order fills first.
void test_time_priority() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Buy, 100, 5);   // older
    ob.add_limit_order(2, Side::Buy, 100, 5);   // newer
    auto trades = ob.add_limit_order(3, Side::Sell, 100, 5);

    CHECK_EQ(trades.size(), std::size_t{1});
    CHECK_EQ(trades[0].maker_id, OrderId{1});   // oldest matched, not id 2
    CHECK_EQ(ob.quantity_at(Side::Buy, 100), Quantity{5}); // id 2 still resting
}

// 7. Price priority: the best-priced level fills first, regardless of age.
void test_price_priority() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Buy, 100, 5);   // older but worse price
    ob.add_limit_order(2, Side::Buy, 101, 5);   // better bid
    auto trades = ob.add_limit_order(3, Side::Sell, 100, 5);

    CHECK_EQ(trades.size(), std::size_t{1});
    CHECK_EQ(trades[0].maker_id, OrderId{2});   // 101 bid matched first
    CHECK_EQ(trades[0].price, Price{101});
    CHECK(ob.best_bid() == 100);                // 100 bid remains
}

// 8. Cancel removes a resting order and advances top of book when needed.
void test_cancel_advances_top_of_book() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Buy, 100, 5);
    ob.add_limit_order(2, Side::Buy, 99, 5);
    CHECK(ob.best_bid() == 100);

    CHECK(ob.cancel_order(1));
    CHECK(ob.best_bid() == 99);                 // best rolled down to the next level
    CHECK_EQ(ob.size(), std::size_t{1});

    CHECK(!ob.cancel_order(1));                  // already gone
    CHECK(!ob.cancel_order(999));               // never existed
}

// 9. A cancelled order cannot be matched afterwards.
void test_cancelled_order_does_not_match() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 5);
    CHECK(ob.cancel_order(1));

    auto trades = ob.add_limit_order(2, Side::Buy, 100, 5);
    CHECK(trades.empty());                       // nothing left to hit
    CHECK(ob.best_bid() == 100);                 // the buy just rests
    CHECK_EQ(ob.size(), std::size_t{1});
}

// 10. quantity_at aggregates multiple orders resting at the same price.
void test_quantity_aggregates_same_price() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Buy, 100, 5);
    ob.add_limit_order(2, Side::Buy, 100, 7);

    CHECK_EQ(ob.quantity_at(Side::Buy, 100), Quantity{12});
    CHECK_EQ(ob.size(), std::size_t{2});
}

// 11. A market buy sweeps asks cheapest-first, then discards the remainder.
void test_market_order_sweeps_and_discards() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 3);
    ob.add_limit_order(2, Side::Sell, 101, 3);
    auto trades = ob.add_market_order(3, Side::Buy, 10);

    CHECK_EQ(trades.size(), std::size_t{2});
    CHECK_EQ(trades[0].price, Price{100});
    CHECK_EQ(trades[1].price, Price{101});
    CHECK(ob.best_ask() == std::nullopt);      // both asks consumed
    CHECK(ob.best_bid() == std::nullopt);      // leftover 4 discarded, never rests
    CHECK_EQ(ob.size(), std::size_t{0});
}

// 12. A market order against an empty book does nothing.
void test_market_order_empty_book() {
    OrderBook ob = make_book();
    auto trades = ob.add_market_order(1, Side::Buy, 5);

    CHECK(trades.empty());
    CHECK(ob.best_bid() == std::nullopt);
    CHECK_EQ(ob.size(), std::size_t{0});
}

// 13. A market sell sweeps bids highest-first.
void test_market_sell_sweeps_bids() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Buy, 100, 3);
    ob.add_limit_order(2, Side::Buy, 99, 3);
    auto trades = ob.add_market_order(3, Side::Sell, 4);

    CHECK_EQ(trades.size(), std::size_t{2});
    CHECK_EQ(trades[0].price, Price{100});     // best bid hit first
    CHECK_EQ(trades[0].qty, Quantity{3});
    CHECK_EQ(trades[1].price, Price{99});
    CHECK_EQ(trades[1].qty, Quantity{1});
    CHECK(ob.best_bid() == 99);
    CHECK_EQ(ob.quantity_at(Side::Buy, 99), Quantity{2});
}

// 14. An IOC limit fills what it can, then cancels the remainder (no resting).
void test_ioc_partial_then_cancels() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 4);
    auto trades = ob.add_limit_order(2, Side::Buy, 100, 10, TimeInForce::IOC);

    CHECK_EQ(trades.size(), std::size_t{1});
    CHECK_EQ(trades[0].qty, Quantity{4});
    CHECK(ob.best_bid() == std::nullopt);      // remainder cancelled, not rested
    CHECK_EQ(ob.size(), std::size_t{0});
}

// 15. An IOC limit that cannot cross rests nothing.
void test_ioc_no_cross_rests_nothing() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 101, 5);
    auto trades = ob.add_limit_order(2, Side::Buy, 100, 5, TimeInForce::IOC);

    CHECK(trades.empty());
    CHECK(ob.best_bid() == std::nullopt);      // IOC did not rest
    CHECK_EQ(ob.quantity_at(Side::Sell, 101), Quantity{5});
    CHECK_EQ(ob.size(), std::size_t{1});
}

// 16. An IOC limit that fully fills behaves like any other full fill.
void test_ioc_full_fill() {
    OrderBook ob = make_book();
    ob.add_limit_order(1, Side::Sell, 100, 5);
    auto trades = ob.add_limit_order(2, Side::Buy, 100, 5, TimeInForce::IOC);

    CHECK_EQ(trades.size(), std::size_t{1});
    CHECK_EQ(trades[0].qty, Quantity{5});
    CHECK_EQ(ob.size(), std::size_t{0});
}

} // namespace

int main() {
    run("resting_and_top_of_book",        &test_resting_and_top_of_book);
    run("no_cross",                        &test_no_cross);
    run("full_fill",                       &test_full_fill);
    run("partial_fill_resting_remains",    &test_partial_fill_resting_remains);
    run("sweep_multiple_levels_then_rest", &test_sweep_multiple_levels_then_rest);
    run("time_priority",                   &test_time_priority);
    run("price_priority",                  &test_price_priority);
    run("cancel_advances_top_of_book",     &test_cancel_advances_top_of_book);
    run("cancelled_order_does_not_match",  &test_cancelled_order_does_not_match);
    run("quantity_aggregates_same_price",  &test_quantity_aggregates_same_price);
    run("market_order_sweeps_and_discards",&test_market_order_sweeps_and_discards);
    run("market_order_empty_book",         &test_market_order_empty_book);
    run("market_sell_sweeps_bids",         &test_market_sell_sweeps_bids);
    run("ioc_partial_then_cancels",        &test_ioc_partial_then_cancels);
    run("ioc_no_cross_rests_nothing",      &test_ioc_no_cross_rests_nothing);
    run("ioc_full_fill",                   &test_ioc_full_fill);

    return summarize();
}

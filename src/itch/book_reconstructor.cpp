#include "ome/itch/book_reconstructor.hpp"

#include <fstream>
#include <iterator>
#include <vector>

namespace ome::itch {

// Note on price ranges: the O(1) OrderBook uses a direct-indexed price ladder, so
// it needs a bounded integer price range. Real ITCH prices are 4-byte fixed-point
// (up to ~429,496.7295), too wide to index directly per symbol. A production build
// would swap the ladder for a map-based price index; for controlled data (and the
// replay tests here) a modest configured range is enough. Orders whose price falls
// outside [min_price_, max_price_] are dropped by insert_order and simply not
// tracked, so later events referencing them become harmless no-ops.

OrderBook& BookReconstructor::book_for(std::uint16_t stock_locate) {
    return books_.try_emplace(stock_locate, min_price_, max_price_).first->second;
}

const OrderBook* BookReconstructor::book(std::uint16_t stock_locate) const {
    auto it = books_.find(stock_locate);
    return it == books_.end() ? nullptr : &it->second;
}

void BookReconstructor::apply(const Message& msg) {
    // Sequential (not else-if) so each bound pointer has its own scope. Messages
    // with no book effect -- SystemEvent, StockDirectory, TradeMessage -- fall
    // through to a no-op.
    if (auto* m = std::get_if<AddOrder>(&msg))                { on_add(*m); return; }
    if (auto* m = std::get_if<OrderExecuted>(&msg))           { reduce(m->order_ref, m->executed_shares); return; }
    if (auto* m = std::get_if<OrderExecutedWithPrice>(&msg))  { reduce(m->order_ref, m->executed_shares); return; }
    if (auto* m = std::get_if<OrderCancel>(&msg))             { reduce(m->order_ref, m->cancelled_shares); return; }
    if (auto* m = std::get_if<OrderDelete>(&msg))             { on_delete(*m); return; }
    if (auto* m = std::get_if<OrderReplace>(&msg))            { on_replace(*m); return; }
}

void BookReconstructor::on_add(const AddOrder& m) {
    OrderBook& b = book_for(m.header.stock_locate);
    if (b.insert_order(m.order_ref, m.side, static_cast<Price>(m.price), m.shares))
        live_[m.order_ref] = LiveOrder{m.header.stock_locate, m.side};
}

void BookReconstructor::reduce(std::uint64_t order_ref, Quantity shares) {
    auto it = live_.find(order_ref);
    if (it == live_.end()) return;                     // unknown / already gone
    OrderBook& b = book_for(it->second.stock_locate);
    const auto remaining = b.reduce_order(order_ref, shares);
    if (remaining && *remaining == 0) live_.erase(it);
}

void BookReconstructor::on_delete(const OrderDelete& m) {
    auto it = live_.find(m.order_ref);
    if (it == live_.end()) return;
    book_for(it->second.stock_locate).cancel_order(m.order_ref);
    live_.erase(it);
}

void BookReconstructor::on_replace(const OrderReplace& m) {
    auto it = live_.find(m.original_order_ref);
    if (it == live_.end()) return;

    // 'U' carries no side or symbol -- recover them from the original order.
    const std::uint16_t locate = it->second.stock_locate;
    const Side          side   = it->second.side;

    OrderBook& b = book_for(locate);
    b.cancel_order(m.original_order_ref);
    live_.erase(it);

    if (b.insert_order(m.new_order_ref, side, static_cast<Price>(m.price), m.shares))
        live_[m.new_order_ref] = LiveOrder{locate, side};
}

std::size_t replay_file(const std::string& path, BookReconstructor& r) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return 0;
    const std::vector<std::uint8_t> buf((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
    return replay(buf.data(), buf.size(), r);
}

} // namespace ome::itch

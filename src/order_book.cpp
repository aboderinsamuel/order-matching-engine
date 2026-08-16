#include "ome/order_book.hpp"

#include <algorithm>

namespace ome {

OrderBook::OrderBook(Price min_price, Price max_price)
    : min_price_(min_price), max_price_(max_price) {
    const std::size_t n = static_cast<std::size_t>(max_price_ - min_price_) + 1;
    bids_.resize(n);
    asks_.resize(n);
}

// ---- order-node pool ------------------------------------------------------

Order* OrderBook::alloc_order() {
    if (!free_list_.empty()) {
        Order* o = free_list_.back();
        free_list_.pop_back();
        *o = Order{};                 // reset recycled node
        return o;
    }
    pool_storage_.emplace_back();     // deque: never invalidates existing nodes
    return &pool_storage_.back();
}

void OrderBook::free_order(Order* o) {
    free_list_.push_back(o);
}

// ---- public API -----------------------------------------------------------

std::vector<Trade> OrderBook::add_limit_order(OrderId id, Side side, Price price,
                                              Quantity qty, TimeInForce tif) {
    if (qty == 0 || !in_range(price) || index_.count(id) != 0)
        return {};                    // reject: nothing to do
    return submit(id, side, price, qty, /*rest_remainder=*/ tif == TimeInForce::GTC);
}

std::vector<Trade> OrderBook::add_market_order(OrderId id, Side side, Quantity qty) {
    if (qty == 0 || index_.count(id) != 0)
        return {};
    // Drive matching with the most aggressive in-range price so match() crosses
    // every level on the opposite side. A market order never rests, so this
    // sentinel price is only ever compared against, never stored in the book.
    const Price sweep_price = (side == Side::Buy) ? max_price_ : min_price_;
    return submit(id, side, sweep_price, qty, /*rest_remainder=*/ false);
}

std::vector<Trade> OrderBook::submit(OrderId id, Side side, Price price,
                                     Quantity qty, bool rest_remainder) {
    std::vector<Trade> trades;
    Order* incoming = alloc_order();
    incoming->id    = id;
    incoming->side  = side;
    incoming->price = price;
    incoming->qty   = qty;

    match(incoming, trades);

    if (incoming->qty > 0 && rest_remainder) {  // GTC limit: remainder rests
        rest_order(incoming);
        index_.emplace(id, incoming);
    } else {                                    // fully filled, or IOC / market
        free_order(incoming);
    }
    return trades;
}

bool OrderBook::cancel_order(OrderId id) {
    auto it = index_.find(id);
    if (it == index_.end()) return false;

    Order* o   = it->second;
    Level& lvl = level_for(o->side, o->price);
    lvl.total_qty -= o->qty;

    const std::ptrdiff_t i = static_cast<std::ptrdiff_t>(idx(o->price));
    unlink(o);

    if (lvl.head == nullptr) {        // level emptied -- advance best if it was top
        if (o->side == Side::Buy  && i == best_bid_idx_) advance_best_bid();
        if (o->side == Side::Sell && i == best_ask_idx_) advance_best_ask();
    }

    index_.erase(it);
    free_order(o);
    return true;
}

bool OrderBook::insert_order(OrderId id, Side side, Price price, Quantity qty) {
    if (qty == 0 || !in_range(price) || index_.count(id) != 0)
        return false;                 // reject: 0 qty, out of range, or duplicate id
    Order* o = alloc_order();
    o->id    = id;
    o->side  = side;
    o->price = price;
    o->qty   = qty;
    rest_order(o);                    // rest straight away -- no matching
    index_.emplace(id, o);
    return true;
}

std::optional<Quantity> OrderBook::reduce_order(OrderId id, Quantity qty) {
    auto it = index_.find(id);
    if (it == index_.end()) return std::nullopt;

    Order* o = it->second;
    if (qty >= o->qty) {              // fully consumed -- remove like a cancel
        cancel_order(id);
        return Quantity{0};
    }
    Level& lvl = level_for(o->side, o->price);
    o->qty        -= qty;             // partial reduction, order stays resting
    lvl.total_qty -= qty;
    return o->qty;
}

std::optional<Price> OrderBook::best_bid() const {
    if (best_bid_idx_ < 0) return std::nullopt;
    return price_at(best_bid_idx_);
}

std::optional<Price> OrderBook::best_ask() const {
    if (best_ask_idx_ < 0) return std::nullopt;
    return price_at(best_ask_idx_);
}

Quantity OrderBook::quantity_at(Side side, Price price) const {
    if (!in_range(price)) return 0;
    const Level& lvl = (side == Side::Buy ? bids_ : asks_)[idx(price)];
    return lvl.total_qty;
}

// ---- matching -------------------------------------------------------------

void OrderBook::match(Order* incoming, std::vector<Trade>& out) {
    if (incoming->side == Side::Buy) {
        // A buy crosses asks priced at or below its limit, cheapest first.
        while (incoming->qty > 0 && best_ask_idx_ >= 0 &&
               price_at(best_ask_idx_) <= incoming->price) {
            Level& lvl = asks_[static_cast<std::size_t>(best_ask_idx_)];
            consume_level(incoming, lvl, out);
            if (lvl.head == nullptr) advance_best_ask();
        }
    } else {
        // A sell crosses bids priced at or above its limit, highest first.
        while (incoming->qty > 0 && best_bid_idx_ >= 0 &&
               price_at(best_bid_idx_) >= incoming->price) {
            Level& lvl = bids_[static_cast<std::size_t>(best_bid_idx_)];
            consume_level(incoming, lvl, out);
            if (lvl.head == nullptr) advance_best_bid();
        }
    }
}

// Fill `incoming` against resting orders at one price level, oldest first,
// until the incoming order is exhausted or the level empties.
void OrderBook::consume_level(Order* incoming, Level& lvl, std::vector<Trade>& out) {
    while (incoming->qty > 0 && lvl.head != nullptr) {
        Order* maker = lvl.head;
        const Quantity fill = std::min(incoming->qty, maker->qty);

        out.push_back(Trade{incoming->id, maker->id, maker->price, fill});

        incoming->qty -= fill;
        maker->qty    -= fill;
        lvl.total_qty -= fill;

        if (maker->qty == 0) {        // maker fully filled -- remove from FIFO
            unlink(maker);
            index_.erase(maker->id);
            free_order(maker);
        }
    }
}

// ---- book maintenance -----------------------------------------------------

void OrderBook::rest_order(Order* o) {
    Level& lvl = level_for(o->side, o->price);
    o->prev = lvl.tail;               // append at the back (newest = lowest priority)
    o->next = nullptr;
    if (lvl.tail) lvl.tail->next = o;
    else          lvl.head = o;
    lvl.tail = o;
    lvl.total_qty += o->qty;

    const std::ptrdiff_t i = static_cast<std::ptrdiff_t>(idx(o->price));
    if (o->side == Side::Buy) {
        if (best_bid_idx_ < 0 || i > best_bid_idx_) best_bid_idx_ = i;
    } else {
        if (best_ask_idx_ < 0 || i < best_ask_idx_) best_ask_idx_ = i;
    }
}

void OrderBook::unlink(Order* o) {
    Level& lvl = level_for(o->side, o->price);
    if (o->prev) o->prev->next = o->next;
    else         lvl.head = o->next;
    if (o->next) o->next->prev = o->prev;
    else         lvl.tail = o->prev;
    o->prev = o->next = nullptr;
}

void OrderBook::advance_best_bid() {
    std::ptrdiff_t i = best_bid_idx_;
    while (i >= 0 && bids_[static_cast<std::size_t>(i)].head == nullptr) --i;
    best_bid_idx_ = i;                // -1 when no bids remain
}

void OrderBook::advance_best_ask() {
    std::ptrdiff_t i = best_ask_idx_;
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t>(asks_.size());
    while (i < n && asks_[static_cast<std::size_t>(i)].head == nullptr) ++i;
    best_ask_idx_ = (i < n) ? i : -1; // -1 when no asks remain
}

} // namespace ome

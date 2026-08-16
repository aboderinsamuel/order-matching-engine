#pragma once

#include "ome/types.hpp"

#include <cstddef>
#include <deque>
#include <optional>
#include <unordered_map>
#include <vector>

namespace ome {

// A price-time priority limit order book.
//
// Design (every hot-path operation is O(1) under a bounded integer price range):
//   * Two "price ladders" -- arrays indexed directly by price in ticks -- give
//     O(1) access to any price level (no tree, no hashing on price).
//   * Each level holds an intrusive doubly-linked FIFO of orders, so appending a
//     new order (time priority) and unlinking a filled/cancelled one are O(1).
//   * A hash index (order id -> node) makes cancel O(1).
//   * best_bid_/best_ask_ track the top of book: O(1) to update on add, and
//     amortized O(1) on remove (worst case, a scan to the next non-empty level).
//
// Matching follows price-then-time priority: an incoming order fills against the
// best opposite price first, and within a price level against the oldest order
// first. Each fill executes at the resting order's price.
class OrderBook {
public:
    // Ladder spans [min_price, max_price] inclusive, in integer ticks.
    OrderBook(Price min_price, Price max_price);

    // Submit a limit order. It crosses against the opposite side by price-time
    // priority, producing one Trade per fill (in execution order). With GTC any
    // unfilled remainder rests in the book; with IOC the remainder is discarded.
    // Orders with quantity 0, an out-of-range price, or a duplicate live id are
    // ignored (no trades, nothing rested).
    std::vector<Trade> add_limit_order(OrderId id, Side side, Price price, Quantity qty,
                                       TimeInForce tif = TimeInForce::GTC);

    // Submit a market order: it sweeps the opposite side from the best price
    // until filled or that side is empty, producing one Trade per fill. A market
    // order never rests -- any unfilled remainder is discarded. Ignored if qty is
    // 0 or the id is already live in the book.
    std::vector<Trade> add_market_order(OrderId id, Side side, Quantity qty);

    // Remove a resting order by id. Returns false if no such order rests. O(1).
    bool cancel_order(OrderId id);

    // --- feed-reconstruction primitives (non-matching) ----------------------
    // Apply exchange events straight to the book, bypassing matching. Used when
    // replaying a market-data feed (e.g. ITCH) whose orders were already matched
    // upstream, so re-matching them here would double-count.

    // Rest an order at (side, price) unconditionally, without matching. Returns
    // false if qty is 0, the price is out of range, or the id is already live.
    bool insert_order(OrderId id, Side side, Price price, Quantity qty);

    // Reduce a resting order by `qty` shares, removing it if it reaches zero.
    // Returns the remaining quantity (0 if removed), or nullopt if id isn't resting.
    std::optional<Quantity> reduce_order(OrderId id, Quantity qty);

    // Top of book, or std::nullopt if that side is empty.
    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;

    // Aggregate resting quantity at a price on one side. O(1).
    Quantity quantity_at(Side side, Price price) const;

    // Count of orders currently resting in the book.
    std::size_t size() const { return index_.size(); }

private:
    struct Level {
        Order*   head{nullptr};   // front of FIFO -- oldest, matches first
        Order*   tail{nullptr};   // back of FIFO -- newest
        Quantity total_qty{0};    // sum of resting qty at this level
    };

    // --- order-node pool: stable pointers, O(1) alloc/free, no hot-path new ---
    Order* alloc_order();
    void   free_order(Order* o);

    // --- ladder helpers ---
    std::size_t idx(Price p) const { return static_cast<std::size_t>(p - min_price_); }
    Price       price_at(std::ptrdiff_t i) const { return static_cast<Price>(min_price_ + i); }
    bool        in_range(Price p) const { return p >= min_price_ && p <= max_price_; }
    Level&      level_for(Side side, Price p) { return (side == Side::Buy ? bids_ : asks_)[idx(p)]; }

    // --- matching / book maintenance ---
    // Shared submit path: match `incoming`, then rest the remainder when
    // rest_remainder is true (GTC limit) or discard it (IOC / market).
    std::vector<Trade> submit(OrderId id, Side side, Price price, Quantity qty, bool rest_remainder);
    void match(Order* incoming, std::vector<Trade>& out);
    void consume_level(Order* incoming, Level& lvl, std::vector<Trade>& out);
    void rest_order(Order* o);
    void unlink(Order* o);
    void advance_best_bid();   // call after the current best bid level empties
    void advance_best_ask();   // call after the current best ask level empties

    Price min_price_;
    Price max_price_;

    std::vector<Level> bids_;            // indexed by idx(price)
    std::vector<Level> asks_;            // indexed by idx(price)
    std::ptrdiff_t     best_bid_idx_{-1}; // highest non-empty bid index, or -1
    std::ptrdiff_t     best_ask_idx_{-1}; // lowest non-empty ask index, or -1

    std::unordered_map<OrderId, Order*> index_;   // id -> node (O(1) cancel)

    std::deque<Order>   pool_storage_;   // stable backing store for order nodes
    std::vector<Order*> free_list_;      // recycled nodes, ready to reuse
};

} // namespace ome

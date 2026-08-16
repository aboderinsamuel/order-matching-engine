#pragma once

#include <cstdint>

namespace ome {

// Core value types. Prices are integer ticks so all comparisons and the
// direct-indexed price ladder stay exact and O(1) (no floating point).
using OrderId  = std::uint64_t;
using Price    = std::int32_t;   // price in integer ticks
using Quantity = std::uint64_t;

enum class Side : std::uint8_t { Buy, Sell };

// Time-in-force for limit orders. GTC (good-till-cancelled) rests any unfilled
// remainder in the book; IOC (immediate-or-cancel) fills what it can right now
// and discards the remainder rather than resting it.
enum class TimeInForce : std::uint8_t { GTC, IOC };

// A resting order. It doubles as a node in its price level's intrusive
// doubly-linked FIFO list (prev/next), which is what makes append and unlink
// O(1) without a separate container.
struct Order {
    OrderId  id{};
    Side     side{};
    Price    price{};
    Quantity qty{};          // remaining (unfilled) quantity
    Order*   prev{nullptr};  // older order at this price level
    Order*   next{nullptr};  // newer order at this price level
};

// One fill between an incoming (taker) order and a resting (maker) order.
// The execution price is always the resting maker's price.
struct Trade {
    OrderId  taker_id{};
    OrderId  maker_id{};
    Price    price{};
    Quantity qty{};
};

} // namespace ome

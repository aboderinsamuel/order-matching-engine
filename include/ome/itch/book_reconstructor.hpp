#pragma once

#include "ome/itch/messages.hpp"
#include "ome/itch/parser.hpp"
#include "ome/order_book.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace ome::itch {

// Rebuilds exchange order books from a stream of decoded ITCH messages.
//
// ITCH is market data: it reports what NASDAQ's matcher already did, as a stream
// of add / execute / cancel / delete / replace events keyed by an order reference
// number. Reconstruction therefore applies these events *without matching* -- an
// Add rests unconditionally, and execute/cancel reduce the referenced order.
//
// Execute/cancel/delete messages carry only the order reference (no symbol, side,
// or price), so the reconstructor keeps a `ref -> {stock locate, side}` map to
// route each event to the right per-symbol book. One OrderBook is kept per stock
// locate, so identical prices in different symbols never mix.
class BookReconstructor {
public:
    // Every per-symbol book spans [min_price, max_price] in ITCH price units
    // (1/10000 dollar). See the note on price ranges in book_reconstructor.cpp.
    BookReconstructor(Price min_price, Price max_price)
        : min_price_(min_price), max_price_(max_price) {}

    // Apply one decoded message. Messages with no effect on the displayed book
    // (system event, stock directory, trade prints) are ignored.
    void apply(const Message& msg);

    // The reconstructed book for a stock locate, or nullptr if none seen yet.
    const OrderBook* book(std::uint16_t stock_locate) const;

    std::size_t symbol_count() const { return books_.size(); }
    std::size_t live_order_count() const { return live_.size(); }

private:
    struct LiveOrder {
        std::uint16_t stock_locate;
        Side          side;
    };

    OrderBook& book_for(std::uint16_t stock_locate);
    void reduce(std::uint64_t order_ref, Quantity shares);   // for E / C / X
    void on_add(const AddOrder& m);
    void on_delete(const OrderDelete& m);
    void on_replace(const OrderReplace& m);

    Price min_price_;
    Price max_price_;
    std::unordered_map<std::uint16_t, OrderBook> books_;
    std::unordered_map<std::uint64_t, LiveOrder> live_;
};

// Replay a length-prefixed ITCH buffer (download-file framing) into a
// reconstructor. Returns the number of bytes consumed.
inline std::size_t replay(const std::uint8_t* data, std::size_t size, BookReconstructor& r) {
    return for_each_message(data, size, [&](const Message& m) { r.apply(m); });
}

// Replay a recorded ITCH session file into a reconstructor. Returns the number of
// bytes consumed, or 0 if the file could not be opened.
std::size_t replay_file(const std::string& path, BookReconstructor& r);

} // namespace ome::itch

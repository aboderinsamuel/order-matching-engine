#pragma once

// Typed representations of the NASDAQ TotalView-ITCH 5.0 messages this project
// models. Only the fields needed downstream (book reconstruction, the trade tape,
// symbol mapping) are decoded; unmodeled message types are skipped by the parser.
//
// Conventions from the ITCH 5.0 spec:
//   * all integers are big-endian on the wire;
//   * timestamps are 48-bit nanoseconds since midnight (held here in a u64);
//   * prices are 4-byte fixed-point with 4 implied decimal places
//     (e.g. the wire value 1503500 means $150.3500);
//   * stock symbols are 8 bytes, right-padded with spaces.

#include "ome/types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace ome::itch {

// The 10-byte header that follows the type byte on every message.
struct Header {
    std::uint16_t stock_locate{};
    std::uint16_t tracking_number{};
    std::uint64_t timestamp{};        // 48-bit value, ns since midnight
};

// 'S' System Event -- session lifecycle markers ('O','S','Q','M','E','C').
struct SystemEvent {
    Header header;
    char   event_code{};
};

// 'R' Stock Directory -- maps a stock locate to its symbol (subset of fields).
struct StockDirectory {
    Header              header;
    std::array<char, 8> stock{};
    char                market_category{};
    char                financial_status{};
    std::uint32_t       round_lot_size{};
};

// 'A' / 'F' Add Order. mpid is populated only for 'F' (add with attribution).
struct AddOrder {
    Header                             header;
    std::uint64_t                      order_ref{};
    Side                               side{};
    std::uint32_t                      shares{};
    std::array<char, 8>                stock{};
    std::uint32_t                      price{};   // fixed-point, 4 decimals
    std::optional<std::array<char, 4>> mpid;
};

// 'E' Order Executed -- reduce the referenced resting order by executed_shares.
struct OrderExecuted {
    Header        header;
    std::uint64_t order_ref{};
    std::uint32_t executed_shares{};
    std::uint64_t match_number{};
};

// 'C' Order Executed With Price -- like 'E' but printed at execution_price.
struct OrderExecutedWithPrice {
    Header        header;
    std::uint64_t order_ref{};
    std::uint32_t executed_shares{};
    std::uint64_t match_number{};
    char          printable{};
    std::uint32_t execution_price{};
};

// 'X' Order Cancel -- reduce the referenced order by cancelled_shares.
struct OrderCancel {
    Header        header;
    std::uint64_t order_ref{};
    std::uint32_t cancelled_shares{};
};

// 'D' Order Delete -- remove the referenced order entirely.
struct OrderDelete {
    Header        header;
    std::uint64_t order_ref{};
};

// 'U' Order Replace -- delete original_order_ref, add new_order_ref @ shares/price.
struct OrderReplace {
    Header        header;
    std::uint64_t original_order_ref{};
    std::uint64_t new_order_ref{};
    std::uint32_t shares{};
    std::uint32_t price{};
};

// 'P' Trade (non-cross) -- a print off the non-displayable book; no book effect.
struct TradeMessage {
    Header              header;
    std::uint64_t       order_ref{};
    Side                side{};
    std::uint32_t       shares{};
    std::array<char, 8> stock{};
    std::uint32_t       price{};
    std::uint64_t       match_number{};
};

// A decoded message is exactly one of the modeled types.
using Message = std::variant<
    SystemEvent, StockDirectory, AddOrder, OrderExecuted, OrderExecutedWithPrice,
    OrderCancel, OrderDelete, OrderReplace, TradeMessage>;

// Trim the trailing spaces ITCH uses to pad symbols to 8 bytes.
inline std::string to_symbol(const std::array<char, 8>& s) {
    std::size_t n = s.size();
    while (n > 0 && s[n - 1] == ' ') --n;
    return std::string(s.data(), n);
}

} // namespace ome::itch

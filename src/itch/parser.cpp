#include "ome/itch/parser.hpp"

#include <cstring>

namespace ome::itch {
namespace {

using detail::read_be16;
using detail::read_be32;
using detail::read_be48;
using detail::read_be64;

Header read_header(const std::uint8_t* body) {
    Header h;
    h.stock_locate    = read_be16(body + 1);
    h.tracking_number = read_be16(body + 3);
    h.timestamp       = read_be48(body + 5);
    return h;
}

// 'A' (36 bytes) and 'F' (40 bytes) share a layout; 'F' appends a 4-byte MPID.
AddOrder decode_add(const std::uint8_t* body, bool with_mpid) {
    AddOrder m;
    m.header    = read_header(body);
    m.order_ref = read_be64(body + 11);
    m.side      = (static_cast<char>(body[19]) == 'B') ? Side::Buy : Side::Sell;
    m.shares    = read_be32(body + 20);
    std::memcpy(m.stock.data(), body + 24, 8);
    m.price     = read_be32(body + 32);
    if (with_mpid) {
        std::array<char, 4> mpid{};
        std::memcpy(mpid.data(), body + 36, 4);
        m.mpid = mpid;
    }
    return m;
}

} // namespace

std::size_t message_length(char type) {
    switch (type) {
        case 'S': return 12;   // System Event
        case 'R': return 39;   // Stock Directory
        case 'H': return 25;   // Stock Trading Action
        case 'Y': return 20;   // Reg SHO Restriction
        case 'L': return 26;   // Market Participant Position
        case 'V': return 35;   // MWCB Decline Level
        case 'W': return 12;   // MWCB Status
        case 'K': return 28;   // IPO Quoting Period Update
        case 'J': return 35;   // LULD Auction Collar
        case 'h': return 21;   // Operational Halt
        case 'A': return 36;   // Add Order
        case 'F': return 40;   // Add Order with MPID Attribution
        case 'E': return 31;   // Order Executed
        case 'C': return 36;   // Order Executed with Price
        case 'X': return 23;   // Order Cancel
        case 'D': return 19;   // Order Delete
        case 'U': return 35;   // Order Replace
        case 'P': return 44;   // Trade (non-cross)
        case 'Q': return 40;   // Cross Trade
        case 'B': return 19;   // Broken Trade
        case 'I': return 50;   // Net Order Imbalance Indicator
        case 'N': return 20;   // Retail Price Improvement Indicator
        default:  return 0;    // not an ITCH 5.0 message type
    }
}

std::optional<Message> decode(const std::uint8_t* body, std::size_t len) {
    if (len == 0) return std::nullopt;

    const char        type = static_cast<char>(body[0]);
    const std::size_t need = message_length(type);
    if (need == 0 || len < need) return std::nullopt;   // unknown or truncated

    switch (type) {
        case 'S': {
            SystemEvent m;
            m.header     = read_header(body);
            m.event_code = static_cast<char>(body[11]);
            return m;
        }
        case 'R': {
            StockDirectory m;
            m.header = read_header(body);
            std::memcpy(m.stock.data(), body + 11, 8);
            m.market_category  = static_cast<char>(body[19]);
            m.financial_status = static_cast<char>(body[20]);
            m.round_lot_size   = read_be32(body + 21);
            return m;
        }
        case 'A': return decode_add(body, /*with_mpid=*/false);
        case 'F': return decode_add(body, /*with_mpid=*/true);
        case 'E': {
            OrderExecuted m;
            m.header         = read_header(body);
            m.order_ref      = read_be64(body + 11);
            m.executed_shares = read_be32(body + 19);
            m.match_number   = read_be64(body + 23);
            return m;
        }
        case 'C': {
            OrderExecutedWithPrice m;
            m.header          = read_header(body);
            m.order_ref       = read_be64(body + 11);
            m.executed_shares = read_be32(body + 19);
            m.match_number    = read_be64(body + 23);
            m.printable       = static_cast<char>(body[31]);
            m.execution_price = read_be32(body + 32);
            return m;
        }
        case 'X': {
            OrderCancel m;
            m.header          = read_header(body);
            m.order_ref       = read_be64(body + 11);
            m.cancelled_shares = read_be32(body + 19);
            return m;
        }
        case 'D': {
            OrderDelete m;
            m.header    = read_header(body);
            m.order_ref = read_be64(body + 11);
            return m;
        }
        case 'U': {
            OrderReplace m;
            m.header             = read_header(body);
            m.original_order_ref = read_be64(body + 11);
            m.new_order_ref      = read_be64(body + 19);
            m.shares             = read_be32(body + 27);
            m.price              = read_be32(body + 31);
            return m;
        }
        case 'P': {
            TradeMessage m;
            m.header       = read_header(body);
            m.order_ref    = read_be64(body + 11);
            m.side         = (static_cast<char>(body[19]) == 'B') ? Side::Buy : Side::Sell;
            m.shares       = read_be32(body + 20);
            std::memcpy(m.stock.data(), body + 24, 8);
            m.price        = read_be32(body + 32);
            m.match_number = read_be64(body + 36);
            return m;
        }
        default:
            return std::nullopt;   // a known ITCH type, but not modeled here
    }
}

} // namespace ome::itch

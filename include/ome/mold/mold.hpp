#pragma once

// MoldUDP64-style packet framing -- the transport wrapper NASDAQ multicasts ITCH
// inside. Each downstream packet is a 20-byte header (session + sequence number +
// message count) followed by that many length-prefixed message blocks. The
// sequence number is what makes packet loss detectable; the message blocks use the
// same 2-byte length prefix as the ITCH download file, so the payload feeds
// straight into the ITCH parser.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ome::mold {

inline constexpr std::size_t   HEADER_SIZE    = 20;      // 10 session + 8 seq + 2 count
inline constexpr std::size_t   SESSION_SIZE   = 10;
inline constexpr std::uint16_t END_OF_SESSION = 0xFFFF;  // message_count sentinel

// The 20-byte downstream packet header.
struct PacketHeader {
    std::array<char, SESSION_SIZE> session{};
    std::uint64_t sequence{};        // sequence number of the FIRST message
    std::uint16_t message_count{};   // 0 = heartbeat, 0xFFFF = end of session
};

// A decoded packet: header plus each raw message body it carried (one ITCH message
// per body, exactly as ome::itch::decode expects).
struct Packet {
    PacketHeader header;
    std::vector<std::vector<std::uint8_t>> messages;
};

// Parse just the 20-byte header. nullopt if fewer than HEADER_SIZE bytes.
std::optional<PacketHeader> parse_header(const std::uint8_t* data, std::size_t size);

// Parse a whole packet (header + length-prefixed message blocks). nullopt if the
// buffer is truncated or internally inconsistent.
std::optional<Packet> decode_packet(const std::uint8_t* data, std::size_t size);

// Build a downstream packet: header (session, sequence, count = messages.size())
// followed by each message framed with a 2-byte big-endian length prefix.
std::vector<std::uint8_t> encode_packet(const std::array<char, SESSION_SIZE>& session,
                                        std::uint64_t sequence,
                                        const std::vector<std::vector<std::uint8_t>>& messages);

} // namespace ome::mold

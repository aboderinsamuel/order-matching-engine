#pragma once

#include "ome/itch/messages.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ome::itch {

namespace detail {
// Big-endian readers. They assemble the value byte by byte, so they are correct
// regardless of the host's endianness (no reinterpret_cast, no byte-swap intrinsics).
inline std::uint16_t read_be16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((std::uint32_t(p[0]) << 8) | p[1]);
}
inline std::uint32_t read_be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16)
         | (std::uint32_t(p[2]) <<  8) |  std::uint32_t(p[3]);
}
inline std::uint64_t read_be48(const std::uint8_t* p) {
    std::uint64_t v = 0;
    for (int i = 0; i < 6; ++i) v = (v << 8) | p[i];
    return v;
}
inline std::uint64_t read_be64(const std::uint8_t* p) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}
} // namespace detail

// Body length in bytes (including the type byte) of an ITCH 5.0 message, or 0 if
// the type byte is not a known ITCH 5.0 message. Covers every 5.0 type, not just
// the ones decode() models, so a raw stream can be validated/skipped safely.
std::size_t message_length(char type);

// Decode one message body -- `body` points at the type byte, `len` is the number
// of bytes available there -- into a typed Message. Returns nullopt if the type
// is not modeled here or the body is shorter than the type's fixed layout needs.
std::optional<Message> decode(const std::uint8_t* body, std::size_t len);

// Walk a buffer in the ITCH download-file framing: each message is preceded by a
// 2-byte big-endian length. Invokes fn(const Message&) for every modeled message
// and silently skips unmodeled ones. Stops cleanly at a 0-length field or a
// truncated trailing message. Returns the number of bytes consumed.
template <class Fn>
std::size_t for_each_message(const std::uint8_t* data, std::size_t size, Fn&& fn) {
    std::size_t off = 0;
    while (off + 2 <= size) {
        const std::uint16_t msg_len = detail::read_be16(data + off);
        if (msg_len == 0) break;                      // end-of-stream marker
        if (off + 2 + msg_len > size) break;          // truncated final message
        if (auto msg = decode(data + off + 2, msg_len))
            fn(*msg);
        off += 2 + static_cast<std::size_t>(msg_len);
    }
    return off;
}

} // namespace ome::itch

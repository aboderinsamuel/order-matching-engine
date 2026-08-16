#pragma once

// Builds big-endian ITCH 5.0 message and stream bytes by hand, so tests can feed
// the parser and reconstructor exactly the bytes NASDAQ would put on the wire.

#include <cstdint>
#include <string>
#include <vector>

struct ItchBuilder {
    std::vector<std::uint8_t> bytes;

    void u8(std::uint8_t v)    { bytes.push_back(v); }
    void ch(char c)            { bytes.push_back(static_cast<std::uint8_t>(c)); }
    void be16(std::uint16_t v) {
        bytes.push_back(static_cast<std::uint8_t>(v >> 8));
        bytes.push_back(static_cast<std::uint8_t>(v));
    }
    void be32(std::uint32_t v) {
        for (int i = 3; i >= 0; --i) bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void be48(std::uint64_t v) {
        for (int i = 5; i >= 0; --i) bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void be64(std::uint64_t v) {
        for (int i = 7; i >= 0; --i) bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    // 8-byte symbol field, right-padded with spaces like ITCH.
    void sym(const std::string& s) {
        for (int i = 0; i < 8; ++i)
            bytes.push_back(static_cast<std::uint8_t>(i < static_cast<int>(s.size()) ? s[i] : ' '));
    }
    // Append `body` framed with its 2-byte big-endian length (download-file format).
    void framed(const ItchBuilder& body) {
        be16(static_cast<std::uint16_t>(body.bytes.size()));
        bytes.insert(bytes.end(), body.bytes.begin(), body.bytes.end());
    }
};

// --- message-body constructors (body only, no length prefix) -----------------
// Tracking number and timestamp are set to 0; they do not affect reconstruction.

inline ItchBuilder itch_add(std::uint16_t locate, std::uint64_t ref, char side,
                            std::uint32_t shares, const std::string& symbol,
                            std::uint32_t price) {
    ItchBuilder b;
    b.ch('A'); b.be16(locate); b.be16(0); b.be48(0);
    b.be64(ref); b.ch(side); b.be32(shares); b.sym(symbol); b.be32(price);
    return b;   // 36 bytes
}

inline ItchBuilder itch_executed(std::uint16_t locate, std::uint64_t ref,
                                 std::uint32_t shares, std::uint64_t match) {
    ItchBuilder b;
    b.ch('E'); b.be16(locate); b.be16(0); b.be48(0);
    b.be64(ref); b.be32(shares); b.be64(match);
    return b;   // 31 bytes
}

inline ItchBuilder itch_cancel(std::uint16_t locate, std::uint64_t ref, std::uint32_t shares) {
    ItchBuilder b;
    b.ch('X'); b.be16(locate); b.be16(0); b.be48(0);
    b.be64(ref); b.be32(shares);
    return b;   // 23 bytes
}

inline ItchBuilder itch_delete(std::uint16_t locate, std::uint64_t ref) {
    ItchBuilder b;
    b.ch('D'); b.be16(locate); b.be16(0); b.be48(0); b.be64(ref);
    return b;   // 19 bytes
}

inline ItchBuilder itch_replace(std::uint16_t locate, std::uint64_t old_ref,
                                std::uint64_t new_ref, std::uint32_t shares,
                                std::uint32_t price) {
    ItchBuilder b;
    b.ch('U'); b.be16(locate); b.be16(0); b.be48(0);
    b.be64(old_ref); b.be64(new_ref); b.be32(shares); b.be32(price);
    return b;   // 35 bytes
}

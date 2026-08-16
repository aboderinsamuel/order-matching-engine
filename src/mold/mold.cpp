#include "ome/mold/mold.hpp"

#include <cstring>

namespace ome::mold {
namespace {

std::uint16_t rd16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((std::uint32_t(p[0]) << 8) | p[1]);
}
std::uint64_t rd64(const std::uint8_t* p) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}
void wr16(std::vector<std::uint8_t>& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v >> 8));
    b.push_back(static_cast<std::uint8_t>(v));
}
void wr64(std::vector<std::uint8_t>& b, std::uint64_t v) {
    for (int i = 7; i >= 0; --i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

} // namespace

std::optional<PacketHeader> parse_header(const std::uint8_t* data, std::size_t size) {
    if (size < HEADER_SIZE) return std::nullopt;
    PacketHeader h;
    std::memcpy(h.session.data(), data, SESSION_SIZE);
    h.sequence      = rd64(data + 10);
    h.message_count = rd16(data + 18);
    return h;
}

std::optional<Packet> decode_packet(const std::uint8_t* data, std::size_t size) {
    auto hdr = parse_header(data, size);
    if (!hdr) return std::nullopt;

    Packet pkt;
    pkt.header = *hdr;
    if (hdr->message_count == END_OF_SESSION) return pkt;   // control, no bodies

    std::size_t off = HEADER_SIZE;
    for (std::uint16_t i = 0; i < hdr->message_count; ++i) {
        if (off + 2 > size) return std::nullopt;            // truncated length
        const std::uint16_t len = rd16(data + off);
        off += 2;
        if (off + len > size) return std::nullopt;          // truncated body
        pkt.messages.emplace_back(data + off, data + off + len);
        off += len;
    }
    return pkt;
}

std::vector<std::uint8_t> encode_packet(const std::array<char, SESSION_SIZE>& session,
                                        std::uint64_t sequence,
                                        const std::vector<std::vector<std::uint8_t>>& messages) {
    std::vector<std::uint8_t> out;
    out.insert(out.end(), session.begin(), session.end());
    wr64(out, sequence);
    wr16(out, static_cast<std::uint16_t>(messages.size()));
    for (const auto& m : messages) {
        wr16(out, static_cast<std::uint16_t>(m.size()));
        out.insert(out.end(), m.begin(), m.end());
    }
    return out;
}

} // namespace ome::mold

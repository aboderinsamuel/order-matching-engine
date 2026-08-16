#pragma once

#include "ome/mold/mold.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace ome::mold {

// Detects sequence gaps in a MoldUDP64 stream and delivers messages strictly in
// order. Messages that arrive ahead of a gap are buffered until the hole is
// filled, so downstream (e.g. book reconstruction) never sees an out-of-order or
// missing update.
class MoldSequencer {
public:
    using MessageFn = std::function<void(std::uint64_t seq, const std::uint8_t* data, std::size_t len)>;
    struct Gap { std::uint64_t from; std::uint64_t count; };

    MoldSequencer(std::uint64_t first_sequence, MessageFn on_message)
        : expected_(first_sequence), on_message_(std::move(on_message)) {}

    // Ingest a packet's messages, the first of which has sequence `sequence`.
    // Delivers any now-contiguous messages in order and buffers the rest.
    void on_packet(std::uint64_t sequence, const std::vector<std::vector<std::uint8_t>>& messages);

    bool          has_gap() const { return !pending_.empty(); }
    Gap           gap() const;                 // leading hole; call only if has_gap()
    std::uint64_t expected_sequence() const { return expected_; }
    std::size_t   buffered() const { return pending_.size(); }

private:
    void drain();
    std::uint64_t expected_;
    MessageFn     on_message_;
    std::map<std::uint64_t, std::vector<std::uint8_t>> pending_;
};

// The authoritative message log and retransmission (rewind) server. It holds every
// message by sequence and re-frames a requested range back into a downstream
// packet -- exactly what a MoldUDP64 request server does when a client NAKs.
class RetransmitStore {
public:
    RetransmitStore(std::array<char, SESSION_SIZE> session, std::uint64_t first_sequence = 1)
        : session_(session), first_(first_sequence) {}

    // Append the next message; returns the sequence number it was assigned.
    std::uint64_t append(std::vector<std::uint8_t> message) {
        const std::uint64_t seq = first_ + log_.size();
        log_.push_back(std::move(message));
        return seq;
    }
    std::uint64_t next_sequence() const { return first_ + log_.size(); }

    // Encode a packet re-sending [from, from+count), clamped to what is stored.
    // Empty if none of that range exists.
    std::vector<std::uint8_t> retransmit(std::uint64_t from, std::uint64_t count) const;

private:
    std::array<char, SESSION_SIZE> session_;
    std::uint64_t first_;
    std::vector<std::vector<std::uint8_t>> log_;
};

// Ties a sequencer to a retransmission source: feed it live packets and it detects
// gaps and *initiates retransmission* against the store until each hole is filled,
// so the message callback sees a complete, in-order stream despite packet loss.
class MoldClient {
public:
    MoldClient(std::uint64_t first_sequence, MoldSequencer::MessageFn on_message,
               const RetransmitStore& store)
        : seq_(first_sequence, std::move(on_message)), store_(store) {}

    void on_live_packet(const Packet& p);

    const MoldSequencer& sequencer() const { return seq_; }
    std::size_t          retransmit_requests() const { return requests_; }

private:
    void recover();
    MoldSequencer          seq_;
    const RetransmitStore& store_;
    std::size_t            requests_ = 0;
};

} // namespace ome::mold

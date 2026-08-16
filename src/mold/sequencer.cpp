#include "ome/mold/sequencer.hpp"

namespace ome::mold {

void MoldSequencer::on_packet(std::uint64_t sequence,
                              const std::vector<std::vector<std::uint8_t>>& messages) {
    for (std::size_t i = 0; i < messages.size(); ++i) {
        const std::uint64_t seq = sequence + i;
        if (seq < expected_) continue;               // already delivered -- ignore
        pending_.emplace(seq, messages[i]);          // dedupe: keeps the first copy
    }
    drain();
}

void MoldSequencer::drain() {
    auto it = pending_.find(expected_);
    while (it != pending_.end()) {
        on_message_(expected_, it->second.data(), it->second.size());
        pending_.erase(it);
        ++expected_;
        it = pending_.find(expected_);
    }
}

MoldSequencer::Gap MoldSequencer::gap() const {
    const std::uint64_t first_buffered = pending_.begin()->first;   // map is ordered
    return Gap{expected_, first_buffered - expected_};
}

std::vector<std::uint8_t> RetransmitStore::retransmit(std::uint64_t from, std::uint64_t count) const {
    if (from < first_) from = first_;
    const std::size_t start = static_cast<std::size_t>(from - first_);

    std::vector<std::vector<std::uint8_t>> msgs;
    for (std::uint64_t k = 0; k < count && start + k < log_.size(); ++k)
        msgs.push_back(log_[start + k]);

    if (msgs.empty()) return {};
    return encode_packet(session_, from, msgs);
}

void MoldClient::on_live_packet(const Packet& p) {
    seq_.on_packet(p.header.sequence, p.messages);
    recover();
}

void MoldClient::recover() {
    while (seq_.has_gap()) {
        const auto g     = seq_.gap();
        const auto bytes = store_.retransmit(g.from, g.count);
        ++requests_;                                  // a NAK was issued
        if (bytes.empty()) break;                     // log exhausted -- can't fill

        const auto rp = decode_packet(bytes.data(), bytes.size());
        if (!rp) break;

        const std::uint64_t before = seq_.expected_sequence();
        seq_.on_packet(rp->header.sequence, rp->messages);
        if (seq_.expected_sequence() == before) break;   // no progress -- avoid loop
    }
}

} // namespace ome::mold

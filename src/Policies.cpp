#include "Policies.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <unordered_map>

namespace {

// Number of bits needed to store a value 0 .. n-1.
std::size_t bitsFor(std::size_t n) {
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < n) {
        ++bits;
    }
    return bits;
}

bool isPowerOfTwo(std::size_t x) {
    return x != 0 && (x & (x - 1)) == 0;
}

}  // namespace

// ============================== LRU ==============================

LruPolicy::LruPolicy(std::size_t numSets, std::size_t ways)
    : ReplacementPolicy(numSets, ways), lastUsed_(numSets * ways, 0) {}

void LruPolicy::onHit(std::size_t set, std::size_t way) {
    lastUsed_[set * ways_ + way] = ++clock_;
}

void LruPolicy::onFill(std::size_t set, std::size_t way) {
    lastUsed_[set * ways_ + way] = ++clock_;
}

std::size_t LruPolicy::chooseVictim(std::size_t set) {
    const std::size_t start = set * ways_;
    std::size_t oldest = 0;
    for (std::size_t way = 1; way < ways_; ++way) {
        if (lastUsed_[start + way] < lastUsed_[start + oldest]) {
            oldest = way;
        }
    }
    return oldest;
}

void LruPolicy::reset() {
    std::fill(lastUsed_.begin(), lastUsed_.end(), 0);
    clock_ = 0;
}

std::size_t LruPolicy::bitsPerSet() const {
    return ways_ * bitsFor(ways_);
}

// ============================== FIFO ==============================

FifoPolicy::FifoPolicy(std::size_t numSets, std::size_t ways)
    : ReplacementPolicy(numSets, ways), next_(numSets, 0) {}

// Empty lines are filled in order 0, 1, 2, ..., so a round-robin pointer
// that always points after the newest line is exactly FIFO.
void FifoPolicy::onFill(std::size_t set, std::size_t way) {
    next_[set] = (way + 1) % ways_;
}

std::size_t FifoPolicy::chooseVictim(std::size_t set) {
    return next_[set];
}

void FifoPolicy::reset() {
    std::fill(next_.begin(), next_.end(), 0);
}

std::size_t FifoPolicy::bitsPerSet() const {
    return bitsFor(ways_);
}

// ============================== Random ==============================

RandomPolicy::RandomPolicy(std::size_t numSets, std::size_t ways, std::uint16_t seed)
    : ReplacementPolicy(numSets, ways), seed_(seed == 0 ? 1 : seed), lfsr_(seed_) {}

std::size_t RandomPolicy::chooseVictim(std::size_t /*set*/) {
    // 16-bit Galois LFSR, polynomial x^16 + x^14 + x^13 + x^11 + 1 (period 65535).
    const bool lsb = lfsr_ & 1u;
    lfsr_ = static_cast<std::uint16_t>(lfsr_ >> 1);
    if (lsb) {
        lfsr_ ^= 0xB400u;
    }
    return lfsr_ % ways_;
}

void RandomPolicy::reset() {
    lfsr_ = seed_;
}

// ============================== Tree-PLRU ==============================

TreePlruPolicy::TreePlruPolicy(std::size_t numSets, std::size_t ways)
    : ReplacementPolicy(numSets, ways), levels_(static_cast<unsigned>(bitsFor(ways))),
      bits_(numSets * ways, 0) {
    if (!isPowerOfTwo(ways)) {
        throw std::invalid_argument("Tree-PLRU needs a power-of-two number of ways");
    }
}

// Walk from the root to `way` and make every node point AWAY from it.
void TreePlruPolicy::touch(std::size_t set, std::size_t way) {
    std::uint8_t* tree = &bits_[set * ways_];
    std::size_t node = 1;
    for (unsigned level = 0; level < levels_; ++level) {
        const std::size_t dir = (way >> (levels_ - 1 - level)) & 1u;  // 0 = left, 1 = right
        tree[node] = static_cast<std::uint8_t>(dir ^ 1u);
        node = 2 * node + dir;
    }
}

// Follow the bits from the root: they lead to the pseudo-least-recently-used way.
std::size_t TreePlruPolicy::chooseVictim(std::size_t set) {
    const std::uint8_t* tree = &bits_[set * ways_];
    std::size_t node = 1;
    while (node < ways_) {
        node = 2 * node + tree[node];
    }
    return node - ways_;
}

void TreePlruPolicy::reset() {
    std::fill(bits_.begin(), bits_.end(), 0);
}

// ============================== RRIP (SRRIP / BRRIP / DRRIP) ==============================

RripPolicy::RripPolicy(std::size_t numSets, std::size_t ways, Mode mode)
    : ReplacementPolicy(numSets, ways), mode_(mode), rrpv_(numSets * ways, kMaxRrpv) {
    // Set dueling: 1 of every `leaderPeriod_` sets is an SRRIP leader and 1 a BRRIP
    // leader (32 sets apart, as in the original paper). Needs at least 4 sets.
    if (mode_ == Mode::Dynamic && numSets >= 4) {
        leaderPeriod_ = std::min<std::size_t>(32, numSets / 2);
    }
}

RripPolicy::SetRole RripPolicy::roleOf(std::size_t set) const {
    if (leaderPeriod_ == 0) {
        return SetRole::StaticLeader;  // too few sets: behave like SRRIP
    }
    const std::size_t r = set % leaderPeriod_;
    if (r == 0) {
        return SetRole::StaticLeader;
    }
    if (r == 1) {
        return SetRole::BimodalLeader;
    }
    return SetRole::Follower;
}

bool RripPolicy::useBimodal(std::size_t set) const {
    switch (mode_) {
        case Mode::Static:
            return false;
        case Mode::Bimodal:
            return true;
        case Mode::Dynamic:
            switch (roleOf(set)) {
                case SetRole::StaticLeader:
                    return false;
                case SetRole::BimodalLeader:
                    return true;
                case SetRole::Follower:
                    return followersUseBimodal();
            }
    }
    return false;
}

void RripPolicy::onHit(std::size_t set, std::size_t way) {
    rrpv_[set * ways_ + way] = 0;  // re-used: expect it again very soon
}

void RripPolicy::onFill(std::size_t set, std::size_t way) {
    // A fill means a miss happened in this set: leader sets vote with PSEL.
    if (mode_ == Mode::Dynamic && leaderPeriod_ != 0) {
        const SetRole role = roleOf(set);
        if (role == SetRole::StaticLeader && psel_ < kPselMax) {
            ++psel_;  // SRRIP missed: lean towards BRRIP
        } else if (role == SetRole::BimodalLeader && psel_ > 0) {
            --psel_;  // BRRIP missed: lean towards SRRIP
        }
    }

    std::uint8_t insert = kMaxRrpv - 1;  // SRRIP: "long" re-reference interval
    if (useBimodal(set)) {
        insert = (bimodalCounter_ == 0) ? kMaxRrpv - 1 : kMaxRrpv;  // mostly "distant"
        bimodalCounter_ = (bimodalCounter_ + 1) % kBimodalPeriod;
    }
    rrpv_[set * ways_ + way] = insert;
}

std::size_t RripPolicy::chooseVictim(std::size_t set) {
    std::uint8_t* r = &rrpv_[set * ways_];
    for (;;) {
        for (std::size_t way = 0; way < ways_; ++way) {
            if (r[way] == kMaxRrpv) {
                return way;
            }
        }
        for (std::size_t way = 0; way < ways_; ++way) {
            ++r[way];  // nobody is "distant" yet: age everyone and look again
        }
    }
}

void RripPolicy::reset() {
    std::fill(rrpv_.begin(), rrpv_.end(), kMaxRrpv);
    bimodalCounter_ = 0;
    psel_ = kPselMid;
}

std::string RripPolicy::name() const {
    switch (mode_) {
        case Mode::Static:
            return "srrip";
        case Mode::Bimodal:
            return "brrip";
        case Mode::Dynamic:
            return "drrip";
    }
    return "rrip";
}

std::size_t RripPolicy::globalBits() const {
    switch (mode_) {
        case Mode::Static:
            return 0;
        case Mode::Bimodal:
            return 5;       // counter 0..31 for the 1-in-32 choice
        case Mode::Dynamic:
            return 5 + 10;  // bimodal counter + 10-bit PSEL
    }
    return 0;
}

// ============================== Belady OPT ==============================

OptimalPolicy::OptimalPolicy(std::size_t numSets, std::size_t ways,
                             const std::vector<std::uint64_t>& blockSequence)
    : ReplacementPolicy(numSets, ways), sequence_(blockSequence),
      nextUse_(blockSequence.size(), kNever), lineNext_(numSets * ways, kNever) {
    // Walk backwards: for each access remember where the same block appears next.
    std::unordered_map<std::uint64_t, std::uint64_t> seenAt;
    for (std::size_t i = sequence_.size(); i-- > 0;) {
        const auto it = seenAt.find(sequence_[i]);
        nextUse_[i] = (it == seenAt.end()) ? kNever : it->second;
        seenAt[sequence_[i]] = i;
    }
}

void OptimalPolicy::onAccess(const AccessInfo& info) {
    if (info.seq >= sequence_.size() || sequence_[info.seq] != info.blockAddr) {
        throw std::logic_error("OPT: the cache sees a different access stream than it was given");
    }
    current_ = nextUse_[info.seq];
}

void OptimalPolicy::onHit(std::size_t set, std::size_t way) {
    lineNext_[set * ways_ + way] = current_;
}

void OptimalPolicy::onFill(std::size_t set, std::size_t way) {
    lineNext_[set * ways_ + way] = current_;
}

std::size_t OptimalPolicy::chooseVictim(std::size_t set) {
    const std::size_t start = set * ways_;
    std::size_t furthest = 0;
    for (std::size_t way = 1; way < ways_; ++way) {
        if (lineNext_[start + way] > lineNext_[start + furthest]) {
            furthest = way;
        }
    }
    return furthest;
}

void OptimalPolicy::reset() {
    std::fill(lineNext_.begin(), lineNext_.end(), kNever);
    current_ = kNever;
}

// ============================== Dueling ==============================

namespace {

std::vector<std::unique_ptr<ReplacementPolicy>> makeCandidates(const std::vector<std::string>& names,
                                                               std::size_t numSets, std::size_t ways) {
    if (names.empty()) {
        throw std::invalid_argument("selector needs at least one candidate policy");
    }
    std::vector<std::unique_ptr<ReplacementPolicy>> out;
    for (const std::string& c : names) {
        if (c.find(':') != std::string::npos || c == "opt") {
            throw std::invalid_argument("selector candidates must be base policies, got " + c);
        }
        out.push_back(makePolicy(c, numSets, ways));
    }
    return out;
}

std::vector<std::string> splitPlus(const std::string& s) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= s.size()) {
        const std::size_t plus = s.find('+', start);
        const std::size_t end = plus == std::string::npos ? s.size() : plus;
        parts.push_back(s.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

}  // namespace

DuelingPolicy::DuelingPolicy(std::size_t numSets, std::size_t ways,
                             const std::vector<std::string>& candidates)
    : ReplacementPolicy(numSets, ways), cands_(makeCandidates(candidates, numSets, ways)),
      sel_(cands_.size()) {
    if (cands_.size() > 1 && numSets >= cands_.size() + 1) {
        period_ = std::min<std::size_t>(32, numSets);
    }
}

std::size_t DuelingPolicy::leaderOf(std::size_t set) const {
    if (period_ == 0) {
        return cands_.size();
    }
    const std::size_t r = set % period_;
    return r < cands_.size() ? r : cands_.size();
}

void DuelingPolicy::onAccess(const AccessInfo& info) {
    for (auto& c : cands_) c->onAccess(info);
}

void DuelingPolicy::onHit(std::size_t set, std::size_t way) {
    for (auto& c : cands_) c->onHit(set, way);
}

void DuelingPolicy::onFill(std::size_t set, std::size_t way) {
    const std::size_t leader = leaderOf(set);
    if (leader < cands_.size()) {
        // A miss in a leader set: candidate `leader` did badly here.
        sel_.miss(leader);
        sel_.update();
    }
    for (auto& c : cands_) c->onFill(set, way);
}

std::size_t DuelingPolicy::chooseVictim(std::size_t set) {
    const std::size_t leader = leaderOf(set);
    return cands_[leader < cands_.size() ? leader : sel_.selected()]->chooseVictim(set);
}

void DuelingPolicy::reset() {
    for (auto& c : cands_) c->reset();
    sel_.reset();
}

std::string DuelingPolicy::name() const {
    std::string n = "duel:";
    for (std::size_t i = 0; i < cands_.size(); ++i) {
        n += (i ? "+" : "") + cands_[i]->name();
    }
    return n;
}

std::size_t DuelingPolicy::bitsPerSet() const {
    std::size_t bits = 0;
    for (const auto& c : cands_) bits += c->bitsPerSet();
    return bits;
}

std::size_t DuelingPolicy::globalBits() const {
    std::size_t bits = 10 * cands_.size() + bitsFor(cands_.size());  // counters + selection
    for (const auto& c : cands_) bits += c->globalBits();
    return bits;
}

// ============================== Shadow selector ==============================


ShadowSelectorPolicy::ShadowSelectorPolicy(std::size_t numSets, std::size_t ways,
                                           const std::vector<std::string>& candidates,
                                           std::size_t samples, unsigned partialTagBits,
                                           bool delayedChoice)
    : ReplacementPolicy(numSets, ways), cands_(makeCandidates(candidates, numSets, ways)),
      sel_(cands_.size()), samples_(samples), partialTagBits_(partialTagBits), delayed_(delayedChoice) {
    if (samples_ == 0 || partialTagBits_ > 32) {
        throw std::invalid_argument("shadow: samples must be > 0 and tag bits <= 32");
    }
    setBits_ = static_cast<unsigned>(bitsFor(numSets));
    sampleEvery_ = std::max<std::size_t>(1, numSets / samples_);
    numSampled_ = numSets / sampleEvery_;
    for (const std::string& c : candidates) {
        shadows_.push_back(Shadow{makePolicy(c, numSampled_, ways),
                                  std::vector<std::uint64_t>(numSampled_ * ways, 0),
                                  std::vector<std::uint8_t>(numSampled_ * ways, 0)});
    }
}

void ShadowSelectorPolicy::onAccess(const AccessInfo& info) {
    victimChoice_ = sel_.selected();  // the registered choice (used when delayed_)
    if (delayed_) {
        sel_.update();                   // new choice from the registered counters
        sel_.missMask(pendingMisses_);   // then learn the previous access's misses
        pendingMisses_ = 0;
    }
    for (auto& c : cands_) c->onAccess(info);

    const std::size_t set = static_cast<std::size_t>(info.blockAddr & (numSets_ - 1));
    if (cands_.size() < 2 || set % sampleEvery_ != 0) {
        return;
    }
    const std::size_t s = set / sampleEvery_;
    const std::uint64_t tag = shadowTag(info.blockAddr);
    for (std::size_t i = 0; i < shadows_.size(); ++i) {
        Shadow& sh = shadows_[i];
        std::uint64_t* tags = &sh.tags[s * ways_];
        std::uint8_t* valid = &sh.valid[s * ways_];
        std::size_t way = ways_;
        for (std::size_t w = 0; w < ways_; ++w) {
            if (valid[w] && tags[w] == tag) { way = w; break; }
        }
        if (way < ways_) {
            sh.policy->onHit(s, way);
            continue;
        }
        if (delayed_) pendingMisses_ |= 1u << i; else sel_.miss(i);
        for (std::size_t w = 0; w < ways_ && way == ways_; ++w) {
            if (!valid[w]) way = w;
        }
        if (way == ways_) way = sh.policy->chooseVictim(s);
        tags[way] = tag;
        valid[way] = 1;
        sh.policy->onFill(s, way);
    }
    if (!delayed_) sel_.update();
}

// Full tag, or an M-bit XOR fold of it (cheap hash, as in many hardware samplers).
std::uint64_t ShadowSelectorPolicy::shadowTag(std::uint64_t blockAddr) const {
    std::uint64_t tag = blockAddr >> setBits_;
    if (partialTagBits_ == 0) {
        return tag;
    }
    const std::uint64_t mask = (std::uint64_t{1} << partialTagBits_) - 1;
    std::uint64_t h = 0;
    while (tag != 0) {
        h ^= tag & mask;
        tag >>= partialTagBits_;
    }
    return h;
}

void ShadowSelectorPolicy::onHit(std::size_t set, std::size_t way) {
    for (auto& c : cands_) c->onHit(set, way);
}

void ShadowSelectorPolicy::onFill(std::size_t set, std::size_t way) {
    for (auto& c : cands_) c->onFill(set, way);
}

std::size_t ShadowSelectorPolicy::chooseVictim(std::size_t set) {
    return cands_[delayed_ ? victimChoice_ : sel_.selected()]->chooseVictim(set);
}

void ShadowSelectorPolicy::reset() {
    for (auto& c : cands_) c->reset();
    for (Shadow& sh : shadows_) {
        sh.policy->reset();
        std::fill(sh.tags.begin(), sh.tags.end(), 0);
        std::fill(sh.valid.begin(), sh.valid.end(), 0);
    }
    sel_.reset();
    victimChoice_ = 0;
    pendingMisses_ = 0;
}

std::string ShadowSelectorPolicy::name() const {
    std::string n = "shadow:";
    for (std::size_t i = 0; i < cands_.size(); ++i) {
        n += (i ? "+" : "") + cands_[i]->name();
    }
    if (samples_ != kDefaultSamples || partialTagBits_ != 0 || delayed_) {
        n += "@s" + std::to_string(samples_);
        if (partialTagBits_ != 0) n += "t" + std::to_string(partialTagBits_);
        if (delayed_) n += "d";
    }
    return n;
}

std::size_t ShadowSelectorPolicy::bitsPerSet() const {
    std::size_t bits = 0;
    for (const auto& c : cands_) bits += c->bitsPerSet();
    return bits;
}

std::size_t ShadowSelectorPolicy::globalBits() const {
    if (cands_.size() < 2) {
        return cands_[0]->globalBits();
    }
    const std::size_t tagBits = partialTagBits_ != 0 ? partialTagBits_ : 32 - 6 - setBits_;
    std::size_t bits = 10 * cands_.size() + bitsFor(cands_.size());
    for (std::size_t i = 0; i < cands_.size(); ++i) {
        bits += cands_[i]->globalBits();
        bits += numSampled_ * ways_ * (tagBits + 1) + shadows_[i].policy->totalBits();
    }
    return bits;
}

// ============================== Factory ==============================

const std::vector<std::string>& policyNames() {
    static const std::vector<std::string> names = {"lru",   "fifo",  "random", "plru",
                                                   "srrip", "brrip", "drrip"};
    return names;
}

std::unique_ptr<ReplacementPolicy> makePolicy(const std::string& name, std::size_t numSets,
                                              std::size_t ways) {
    if (name == "lru") return std::make_unique<LruPolicy>(numSets, ways);
    if (name == "fifo") return std::make_unique<FifoPolicy>(numSets, ways);
    if (name == "random") return std::make_unique<RandomPolicy>(numSets, ways);
    if (name == "plru") return std::make_unique<TreePlruPolicy>(numSets, ways);
    if (name == "srrip") return std::make_unique<RripPolicy>(numSets, ways, RripPolicy::Mode::Static);
    if (name == "brrip") return std::make_unique<RripPolicy>(numSets, ways, RripPolicy::Mode::Bimodal);
    if (name == "drrip") return std::make_unique<RripPolicy>(numSets, ways, RripPolicy::Mode::Dynamic);
    if (name.rfind("duel:", 0) == 0) {
        return std::make_unique<DuelingPolicy>(numSets, ways, splitPlus(name.substr(5)));
    }
    if (name.rfind("shadow:", 0) == 0) {
        std::string body = name.substr(7);
        std::size_t samples = ShadowSelectorPolicy::kDefaultSamples;
        unsigned tagBits = 0;
        bool delayed = false;
        const std::size_t at = body.find('@');
        if (at != std::string::npos) {
            const std::string opt = body.substr(at + 1);  // "s8t8", "s8", "t8"
            body.erase(at);
            std::size_t i = 0;
            while (i < opt.size()) {
                const char key = opt[i++];
                if (key == 'd') {
                    delayed = true;
                    continue;
                }
                std::size_t j = i;
                while (j < opt.size() && std::isdigit(static_cast<unsigned char>(opt[j]))) ++j;
                if (j == i || (key != 's' && key != 't')) {
                    throw std::invalid_argument("bad shadow options: " + opt);
                }
                const unsigned long v = std::stoul(opt.substr(i, j - i));
                if (key == 's') samples = v; else tagBits = static_cast<unsigned>(v);
                i = j;
            }
        }
        return std::make_unique<ShadowSelectorPolicy>(numSets, ways, splitPlus(body), samples, tagBits, delayed);
    }
    if (name == "opt") {
        throw std::invalid_argument("opt needs the future access sequence: use OptimalPolicy directly");
    }
    throw std::invalid_argument("unknown replacement policy: " + name);
}

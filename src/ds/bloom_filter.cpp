#include "flashkv/ds/bloom_filter.hpp"

#include <algorithm>
#include <cmath>

#include "flashkv/types.hpp"

namespace flashkv::ds {

namespace {

constexpr uint64_t SplitMix64(uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

constexpr std::size_t kHeaderSize = 12;  // u64 num_bits + u32 num_hashes

}  // namespace

BloomFilter::BloomFilter(std::size_t expected_items, double false_positive_rate) {
    const double n = static_cast<double>(std::max<std::size_t>(expected_items, 1));
    const double p = std::clamp(false_positive_rate, 1e-6, 0.5);
    constexpr double kLn2 = 0.69314718055994530942;
    const double m = std::ceil(-(n * std::log(p)) / (kLn2 * kLn2));
    num_bits_ = std::max<std::size_t>(static_cast<std::size_t>(m), 64);
    const double k = std::round((static_cast<double>(num_bits_) / n) * kLn2);
    num_hashes_ = std::clamp<std::size_t>(static_cast<std::size_t>(k), 1, 16);
    bits_.assign((num_bits_ + 7) / 8, 0);
}

BloomFilter::BloomFilter(std::size_t num_bits, std::size_t num_hashes, std::vector<uint8_t> bits)
    : num_bits_(num_bits), num_hashes_(num_hashes), bits_(std::move(bits)) {}

uint64_t BloomFilter::Hash1(std::string_view key) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : key) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return SplitMix64(h);
}

uint64_t BloomFilter::Hash2(std::string_view key) noexcept {
    uint64_t h = 0x517CC1B727220A95ULL;
    for (unsigned char c : key) {
        h = (h * 33ULL) ^ c;
    }
    uint64_t res = SplitMix64(h ^ key.size());
    return (res == 0) ? 0x9E3779B97F4A7C15ULL : res;
}

void BloomFilter::Add(std::string_view key) {
    if (num_bits_ == 0) return;
    const uint64_t h1 = Hash1(key);
    const uint64_t h2 = Hash2(key);
    for (std::size_t i = 0; i < num_hashes_; ++i) {
        const std::size_t bit = static_cast<std::size_t>((h1 + i * h2) % num_bits_);
        bits_[bit / 8] |= static_cast<uint8_t>(1u << (bit % 8));
    }
}

bool BloomFilter::MightContain(std::string_view key) const {
    if (num_bits_ == 0) return true;
    const uint64_t h1 = Hash1(key);
    const uint64_t h2 = Hash2(key);
    for (std::size_t i = 0; i < num_hashes_; ++i) {
        const std::size_t bit = static_cast<std::size_t>((h1 + i * h2) % num_bits_);
        if ((bits_[bit / 8] & static_cast<uint8_t>(1u << (bit % 8))) == 0) {
            return false;
        }
    }
    return true;
}

std::string BloomFilter::Serialize() const {
    std::string out;
    out.reserve(kHeaderSize + bits_.size());
    codec::AppendU64LE(out, static_cast<uint64_t>(num_bits_));
    codec::AppendU32LE(out, static_cast<uint32_t>(num_hashes_));
    out.append(reinterpret_cast<const char*>(bits_.data()), bits_.size());
    return out;
}

bool BloomFilter::Deserialize(std::string_view bytes, BloomFilter* out) {
    if (!out || bytes.size() < kHeaderSize) return false;
    const uint64_t num_bits = codec::ReadU64LE(bytes.data());
    const uint32_t num_hashes = codec::ReadU32LE(bytes.data() + 8);
    if (num_bits == 0 || num_hashes == 0) return false;
    const std::size_t expected_bytes = static_cast<std::size_t>((num_bits + 7) / 8);
    if (bytes.size() != kHeaderSize + expected_bytes) return false;

    std::vector<uint8_t> bits(expected_bytes);
    std::copy_n(reinterpret_cast<const uint8_t*>(bytes.data() + kHeaderSize),
                expected_bytes, bits.begin());
    *out = BloomFilter(static_cast<std::size_t>(num_bits), num_hashes, std::move(bits));
    return true;
}

}  // namespace flashkv::ds

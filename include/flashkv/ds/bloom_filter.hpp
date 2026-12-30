#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "flashkv/storage_engine.hpp"

namespace flashkv::ds {

// From-scratch Bloom Filter using double hashing: (h1 + i * h2) mod m.
class BloomFilter final : public IFilter {
public:
    BloomFilter(std::size_t expected_items, double false_positive_rate);

    void Add(std::string_view key) override;
    bool MightContain(std::string_view key) const override;
    std::string Serialize() const override;

    static bool Deserialize(std::string_view bytes, BloomFilter* out);

    std::size_t BitCount() const noexcept { return num_bits_; }
    std::size_t HashCount() const noexcept { return num_hashes_; }

private:
    BloomFilter(std::size_t num_bits, std::size_t num_hashes, std::vector<uint8_t> bits);

    static uint64_t Hash1(std::string_view key) noexcept;
    static uint64_t Hash2(std::string_view key) noexcept;

    std::size_t num_bits_{0};
    std::size_t num_hashes_{0};
    std::vector<uint8_t> bits_;
};

}  // namespace flashkv::ds

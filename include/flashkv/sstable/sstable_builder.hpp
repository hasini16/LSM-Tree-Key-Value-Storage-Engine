#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "flashkv/types.hpp"

namespace flashkv::sstable {

inline constexpr uint32_t kSSTableMagic = 0x464C4B56u;  // "FLKV"
inline constexpr std::size_t kFooterSize = 36;

struct SSTableMeta {
    uint64_t id{0};
    uint32_t level{0};
    std::string path;
    std::string min_key;
    std::string max_key;
    uint64_t max_seq_num{0};
    uint64_t file_size_bytes{0};
    uint64_t entry_count{0};
};

// Builds an immutable SSTable file:
//   [Data Block][Sparse Index Block][Bloom Filter Block][Footer (36B)]
class SSTableBuilder {
public:
    SSTableBuilder(std::size_t sparse_index_interval, double bloom_fp_rate);

    Status Build(const std::filesystem::path& path,
                 uint64_t id,
                 uint32_t level,
                 const std::vector<Entry>& sorted_entries,
                 SSTableMeta* out_meta) const;

private:
    std::size_t sparse_index_interval_{16};
    double bloom_fp_rate_{0.01};
};

}  // namespace flashkv::sstable

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "flashkv/types.hpp"

namespace flashkv::wal {

enum class OpType : uint8_t {
    kPut = 1,
    kDelete = 2
};

// Binary WAL record layout (all integers little-endian):
//   [crc32: 4B][seq_num: 8B][op_type: 1B][key_len: 4B][val_len: 4B][key_bytes][val_bytes]
// CRC32 covers [seq_num .. val_bytes].
struct WALRecord {
    static constexpr std::size_t kHeaderSize = 4 + 8 + 1 + 4 + 4;  // 21 bytes

    uint64_t seq_num{0};
    OpType op_type{OpType::kPut};
    std::string key;
    std::string value;

    std::string Encode() const;

    enum class DecodeStatus : uint8_t {
        kOk = 0,
        kTruncated,
        kCorrupted
    };

    static DecodeStatus Decode(std::string_view buffer,
                               std::size_t offset,
                               WALRecord* out,
                               std::size_t* bytes_consumed);

    Entry ToEntry() const;
};

}  // namespace flashkv::wal

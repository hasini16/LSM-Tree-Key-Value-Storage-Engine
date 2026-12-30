#include "flashkv/wal/wal_record.hpp"

#include "flashkv/ds/crc32.hpp"

namespace flashkv::wal {

std::string WALRecord::Encode() const {
    std::string payload;
    payload.reserve(8 + 1 + 4 + 4 + key.size() + value.size());
    codec::AppendU64LE(payload, seq_num);
    codec::AppendU8(payload, static_cast<uint8_t>(op_type));
    codec::AppendU32LE(payload, static_cast<uint32_t>(key.size()));
    codec::AppendU32LE(payload, static_cast<uint32_t>(value.size()));
    payload.append(key);
    payload.append(value);

    const uint32_t crc = ds::CRC32::Compute(payload);
    std::string frame;
    frame.reserve(4 + payload.size());
    codec::AppendU32LE(frame, crc);
    frame.append(payload);
    return frame;
}

WALRecord::DecodeStatus WALRecord::Decode(std::string_view buffer,
                                          std::size_t offset,
                                          WALRecord* out,
                                          std::size_t* bytes_consumed) {
    if (offset >= buffer.size() || buffer.size() - offset < kHeaderSize) {
        return DecodeStatus::kTruncated;
    }

    const char* p = buffer.data() + offset;
    const uint32_t expected_crc = codec::ReadU32LE(p);
    const uint64_t seq_num = codec::ReadU64LE(p + 4);
    const uint8_t op_raw = codec::ReadU8(p + 12);
    const uint32_t key_len = codec::ReadU32LE(p + 13);
    const uint32_t val_len = codec::ReadU32LE(p + 17);

    if (op_raw != static_cast<uint8_t>(OpType::kPut) &&
        op_raw != static_cast<uint8_t>(OpType::kDelete)) {
        return DecodeStatus::kCorrupted;
    }

    const std::size_t payload_size = 8 + 1 + 4 + 4 + static_cast<std::size_t>(key_len) +
                                     static_cast<std::size_t>(val_len);
    const std::size_t total_size = 4 + payload_size;
    if (total_size < kHeaderSize || buffer.size() - offset < total_size) {
        return DecodeStatus::kTruncated;
    }

    const uint32_t actual_crc = ds::CRC32::Compute(p + 4, payload_size);
    if (actual_crc != expected_crc) {
        return DecodeStatus::kCorrupted;
    }

    if (out) {
        out->seq_num = seq_num;
        out->op_type = static_cast<OpType>(op_raw);
        out->key.assign(p + kHeaderSize, key_len);
        out->value.assign(p + kHeaderSize + key_len, val_len);
    }
    if (bytes_consumed) {
        *bytes_consumed = total_size;
    }
    return DecodeStatus::kOk;
}

Entry WALRecord::ToEntry() const {
    return Entry{key, value, seq_num, op_type == OpType::kDelete};
}

}  // namespace flashkv::wal

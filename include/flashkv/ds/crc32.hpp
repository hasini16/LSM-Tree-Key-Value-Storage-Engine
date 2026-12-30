#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace flashkv::ds {

// Table-driven IEEE 802.3 CRC32 checksum implemented from scratch.
class CRC32 {
public:
    static uint32_t Compute(const void* data, std::size_t length) noexcept;
    static uint32_t Compute(std::string_view view) noexcept;
    static uint32_t Extend(uint32_t init_crc, const void* data, std::size_t length) noexcept;
};

}  // namespace flashkv::ds

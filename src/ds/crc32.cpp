#include "flashkv/ds/crc32.hpp"

#include <array>

namespace flashkv::ds {

namespace {

constexpr uint32_t kPolynomial = 0xEDB88320u;

constexpr std::array<uint32_t, 256> BuildTable() noexcept {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int j = 0; j < 8; ++j) {
            if (c & 1u) {
                c = kPolynomial ^ (c >> 1u);
            } else {
                c >>= 1u;
            }
        }
        table[i] = c;
    }
    return table;
}

constexpr auto kTable = BuildTable();

}  // namespace

uint32_t CRC32::Extend(uint32_t init_crc, const void* data, std::size_t length) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t crc = init_crc ^ 0xFFFFFFFFu;
    for (std::size_t i = 0; i < length; ++i) {
        crc = kTable[(crc ^ bytes[i]) & 0xFFu] ^ (crc >> 8u);
    }
    return crc ^ 0xFFFFFFFFu;
}

uint32_t CRC32::Compute(const void* data, std::size_t length) noexcept {
    return Extend(0u, data, length);
}

uint32_t CRC32::Compute(std::string_view view) noexcept {
    return Compute(view.data(), view.size());
}

}  // namespace flashkv::ds

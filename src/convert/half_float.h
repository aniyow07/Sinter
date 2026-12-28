#pragma once

#include <bit>
#include <cstdint>

namespace sinter::convert {

// IEEE 754 half precision to single precision. Exact: every half is also a float.
inline float halfToFloat(std::uint16_t half)
{
    const std::uint32_t sign = std::uint32_t(half & 0x8000u) << 16;
    const std::uint32_t exponent = (half >> 10) & 0x1fu;
    const std::uint32_t mantissa = half & 0x3ffu;
    if (exponent == 0) {  // zero or subnormal: mantissa * 2^-24
        const float value = float(mantissa) * 0x1p-24f;
        return std::bit_cast<float>(std::bit_cast<std::uint32_t>(value) | sign);
    }
    const std::uint32_t wide = exponent == 31 ? 255u : exponent + 112u;  // infinity/NaN stay so
    return std::bit_cast<float>(sign | (wide << 23) | (mantissa << 13));
}

}  // namespace sinter::convert

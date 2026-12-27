/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef FLOAT_BITS_HPP
#define FLOAT_BITS_HPP

#include <bit>
#include <cstdint>

namespace VoidLight {

// Bit-level finite checks. Release compiles first-party TUs with -ffast-math,
// which lets the compiler treat std::isfinite as always true.
[[nodiscard]] inline bool isFiniteFloat(float value) noexcept {
    return (std::bit_cast<std::uint32_t>(value) & 0x7f800000u) != 0x7f800000u;
}

[[nodiscard]] inline bool isFiniteFloat(double value) noexcept {
    return (std::bit_cast<std::uint64_t>(value) & 0x7ff0000000000000ull) !=
        0x7ff0000000000000ull;
}

} // namespace VoidLight

#endif // FLOAT_BITS_HPP

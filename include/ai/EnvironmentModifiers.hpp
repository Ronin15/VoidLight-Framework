/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#ifndef ENVIRONMENT_MODIFIERS_HPP
#define ENVIRONMENT_MODIFIERS_HPP

#include "events/TimeEvent.hpp"
#include <cstdint>

enum class WeatherType;

inline constexpr float kEnvironmentScaleMin = 0.25f;
inline constexpr float kEnvironmentScaleMax = 1.5f;

struct EnvironmentSnapshot {
    float detectionScale{1.0f};
    float moveSpeedScale{1.0f};
    float cautionScale{1.0f};
    TimePeriod period{TimePeriod::Day};
};

[[nodiscard]] EnvironmentSnapshot combineEnvironmentScales(
    TimePeriod period, WeatherType weather);

[[nodiscard]] inline float applyCautionScale(float value, float cautionScale) {
    return value * cautionScale;
}

#endif // ENVIRONMENT_MODIFIERS_HPP

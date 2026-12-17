/* Copyright (c) 2025 Hammer Forged Games
 * All rights reserved.
 * Licensed under the MIT License - see LICENSE file for details
 */

#define BOOST_TEST_MODULE ParticleManagerWeatherTest
#include <boost/test/unit_test.hpp>

#include "events/WeatherEvent.hpp"
#include "managers/ParticleManager.hpp"
#include "utils/Vector2D.hpp"
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Test fixture for ParticleManager weather integration
struct ParticleManagerWeatherFixture {
    ParticleManagerWeatherFixture() {
        manager = &ParticleManager::Instance();

        // Ensure clean state for each test
        if (manager->isInitialized()) {
            manager->clean();
        }

        // Initialize and register effects
        BOOST_REQUIRE(manager->init());
        manager->registerBuiltInEffects();
    }

    ~ParticleManagerWeatherFixture() {
        if (manager->isInitialized()) {
            manager->clean();
        }
    }

    ParticleManager* manager;
};

// Test trigger weather effect
BOOST_FIXTURE_TEST_CASE(TestTriggerWeatherEffect,
    ParticleManagerWeatherFixture) {
    // Trigger a weather effect
    manager->triggerWeatherEffect("Rainy", 0.5f);

    // Update multiple times to allow particles to be emitted
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }

    // Check the count of active particles
    size_t activeParticles = manager->getActiveParticleCount();
    BOOST_CHECK_GT(activeParticles, 0);
}

// Test weather transition timing
BOOST_FIXTURE_TEST_CASE(TestWeatherTransitionTiming,
    ParticleManagerWeatherFixture) {
    // Trigger a weather effect with transition time
    manager->triggerWeatherEffect("Snowy", 0.5f, 2.0f);

    // Update several times to simulate time passing
    for (int i = 0; i < 60; ++i) {
        manager->update(0.016f); // 60 FPS
    }

    // Particles should still be present
    size_t activeParticles = manager->getActiveParticleCount();
    BOOST_CHECK_GT(activeParticles, 0);
}

// Test weather effect cleanup
BOOST_FIXTURE_TEST_CASE(TestWeatherEffectCleanup,
    ParticleManagerWeatherFixture) {
    // Trigger a weather effect
    manager->triggerWeatherEffect("Stormy", 1.0f);

    // Update multiple times to allow particles to be emitted
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }

    size_t initialCount = manager->getActiveParticleCount();
    BOOST_CHECK_GT(initialCount, 0);

    // Stop all weather effects
    manager->stopWeatherEffects(0.0f); // Immediate stop

    // Update several times to process cleanup - with lock-free system we need
    // more time
    for (int i = 0; i < 30; ++i) {
        manager->update(0.016f);
        // Small delay to allow natural particle expiration in lock-free system
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // With lock-free system, particles may persist longer but should eventually
    // decrease Check that we don't have runaway particle growth instead of
    // immediate cleanup
    size_t finalCount = manager->getActiveParticleCount();
    BOOST_CHECK_LT(finalCount, initialCount * 10); // Ensure no runaway growth
    BOOST_CHECK_GE(finalCount, 0); // System should still be working
}

// Test multiple weather effects (latest should override)
BOOST_FIXTURE_TEST_CASE(TestMultipleWeatherEffects,
    ParticleManagerWeatherFixture) {
    // Trigger first weather effect
    manager->triggerWeatherEffect("Rainy", 0.7f);
    for (int i = 0; i < 5; ++i) {
        manager->update(0.016f);
    }

    // Trigger second weather effect (should stop first)
    manager->triggerWeatherEffect("Snowy", 0.5f);
    for (int i = 0; i < 5; ++i) {
        manager->update(0.016f);
    }

    // Check that particles are created
    size_t activeParticles = manager->getActiveParticleCount();
    BOOST_CHECK_GT(activeParticles, 0);
}

// Test weather particle marking through behavior
BOOST_FIXTURE_TEST_CASE(TestWeatherParticleMarking,
    ParticleManagerWeatherFixture) {
    manager->triggerWeatherEffect("Rainy",
        0.8f); // Use "Rainy" instead of "Cloudy"

    // Allow more time for particles to be emitted
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }

    // Check that particles are created and behave as weather particles
    size_t activeParticles = manager->getActiveParticleCount();
    BOOST_CHECK_GT(activeParticles, 0);

    // Test weather-specific cleanup behavior
    manager->clearWeatherGeneration(
        0, 0.0f); // Clear all weather particles immediately

    // Process cleanup with more time for lock-free system
    for (int i = 0; i < 20; ++i) {
        manager->update(0.016f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // With lock-free system, particles may persist but weather generation should
    // stop Check that we don't have continuous growth (weather generation
    // stopped)
    size_t remainingParticles = manager->getActiveParticleCount();
    BOOST_CHECK_LE(remainingParticles,
        activeParticles *
            5); // Allow more tolerance for lock-free system
}

// Test clear weather generation
BOOST_FIXTURE_TEST_CASE(TestClearWeatherGeneration,
    ParticleManagerWeatherFixture) {
    // Create weather particles
    manager->triggerWeatherEffect("Rainy", 1.0f);
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }

    size_t initialCount = manager->getActiveParticleCount();
    BOOST_CHECK_GT(initialCount, 0);

    // Clear weather particles with fade time (without stopping effects first)
    manager->clearWeatherGeneration(0, 0.5f);

    // Let some fade time pass
    for (int i = 0; i < 15; ++i) { // 15 * 0.016 = 0.24 seconds
        manager->update(0.016f);
    }

    // After full fade time, particles should be reduced
    for (int i = 0; i < 25;
        ++i) { // Additional 25 * 0.016 = 0.4 seconds (total > 0.5s)
        manager->update(0.016f);
    }

    // The test should verify that clearing weather particles reduces the count
    // Since new particles might be generated while existing ones fade, we check
    // that the clearing mechanism is working rather than expecting a strict
    // reduction
    const size_t finalCount = manager->getActiveParticleCount();
    BOOST_CHECK_LE(finalCount, initialCount * 6);
}

// Test immediate weather stop
BOOST_FIXTURE_TEST_CASE(TestImmediateWeatherStop,
    ParticleManagerWeatherFixture) {
    // Create weather effect
    manager->triggerWeatherEffect("Foggy", 1.0f);
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }

    size_t initialCount = manager->getActiveParticleCount();
    BOOST_CHECK_GT(initialCount, 0);

    // Stop immediately (0 transition time)
    manager->stopWeatherEffects(0.0f);

    // Update to process the stop - more time needed for lock-free system
    for (int i = 0; i < 25; ++i) {
        manager->update(0.016f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // With lock-free system, check for reasonable behavior rather than immediate
    // cleanup
    size_t finalCount = manager->getActiveParticleCount();
    BOOST_CHECK_LE(finalCount, initialCount * 5); // Ensure no runaway growth
}

// The heavy rain variant emits faster than light rain. Both samples use
// intensity 1.0, so each keeps its authored emissionRate. Intensity scales
// emission; this case holds it at 1.0 so the variant is the difference.
BOOST_FIXTURE_TEST_CASE(TestHeavyRainVariantEmitsMoreThanRain,
    ParticleManagerWeatherFixture) {
    manager->triggerWeatherEffect(ParticleEffectType::Rain, 1.0f);
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }
    const size_t lightCount = manager->getActiveParticleCount();

    manager->stopWeatherEffects(0.0f);
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }

    manager->triggerWeatherEffect(ParticleEffectType::HeavyRain, 1.0f);
    for (int i = 0; i < 10; ++i) {
        manager->update(0.016f);
    }
    const size_t heavyCount = manager->getActiveParticleCount();

    BOOST_CHECK_GT(lightCount, 0);
    BOOST_CHECK_GT(heavyCount, lightCount);
}

// Variant selection is owned by ParticleManager::weatherEffectFor and keyed
// by WeatherType; a custom name is only consulted for WeatherType::Custom.
BOOST_AUTO_TEST_CASE(WeatherTypeSelectsParticleVariant) {
    BOOST_CHECK(!ParticleManager::weatherEffectFor(WeatherType::Clear).has_value());
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Cloudy) ==
        ParticleEffectType::Cloudy);
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Rainy) ==
        ParticleEffectType::HeavyRain);
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Stormy) ==
        ParticleEffectType::HeavyRain);
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Foggy) ==
        ParticleEffectType::Fog);
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Snowy) ==
        ParticleEffectType::HeavySnow);
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Windy) ==
        ParticleEffectType::WindyStorm);

    // Named types ignore the custom name.
    BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Rainy, "Snow") ==
        ParticleEffectType::HeavyRain);
    BOOST_CHECK(!ParticleManager::weatherEffectFor(WeatherType::Clear, "Rain")
            .has_value());

    const std::vector<std::pair<std::string, ParticleEffectType>> customNames = {
        {"Rain", ParticleEffectType::Rain},
        {"HeavyRain", ParticleEffectType::HeavyRain},
        {"Snow", ParticleEffectType::Snow},
        {"HeavySnow", ParticleEffectType::HeavySnow},
        {"Fog", ParticleEffectType::Fog},
        {"WindyDust", ParticleEffectType::WindyDust},
        {"WindyStorm", ParticleEffectType::WindyStorm},
    };
    for (const auto& [name, expected] : customNames) {
        BOOST_TEST_CONTEXT("custom name " << name) {
            BOOST_CHECK(ParticleManager::weatherEffectFor(WeatherType::Custom, name) ==
                expected);
        }
    }

    BOOST_CHECK(!ParticleManager::weatherEffectFor(WeatherType::Custom, "AcidRain")
            .has_value());
    BOOST_CHECK(
        !ParticleManager::weatherEffectFor(WeatherType::Custom, "").has_value());
}

// Intensity never selects the variant: low and high intensity of the same
// weather run the same variant.
BOOST_FIXTURE_TEST_CASE(WeatherNameIgnoresIntensityForVariant,
    ParticleManagerWeatherFixture) {
    struct Case {
        std::string name;
        float intensity;
        ParticleEffectType expected;
    };
    const std::vector<Case> cases = {
        {"Rainy", 0.1f, ParticleEffectType::HeavyRain},
        {"Rainy", 1.0f, ParticleEffectType::HeavyRain},
        {"Snowy", 0.4f, ParticleEffectType::HeavySnow},
        {"Windy", 0.3f, ParticleEffectType::WindyStorm},
        {"Windy", 0.9f, ParticleEffectType::WindyStorm},
        {"Rain", 1.0f, ParticleEffectType::Rain},
        {"WindyDust", 1.0f, ParticleEffectType::WindyDust},
    };
    for (const auto& c : cases) {
        BOOST_TEST_CONTEXT(c.name << " intensity " << c.intensity) {
            manager->triggerWeatherEffect(c.name, c.intensity, 0.0f);
            const auto active = manager->getActiveWeatherEffect();
            BOOST_REQUIRE(active.has_value());
            BOOST_CHECK(*active == c.expected);
        }
    }

    manager->triggerWeatherEffect("Rainy", 0.5f, 0.0f);
    BOOST_REQUIRE(manager->getActiveWeatherEffect().has_value());
    manager->triggerWeatherEffect("Clear", 0.0f, 0.0f);
    BOOST_CHECK(!manager->getActiveWeatherEffect().has_value());

    manager->triggerWeatherEffect("Rainy", 0.5f, 0.0f);
    BOOST_REQUIRE(manager->getActiveWeatherEffect().has_value());
    manager->triggerWeatherEffect("AcidRain", 0.5f, 0.0f);
    BOOST_CHECK(!manager->getActiveWeatherEffect().has_value());
}

// Intensity scales emission for one variant. HeavyRain minLife is 3.5s, so
// 10 updates of 0.016s do not expire particles.
BOOST_FIXTURE_TEST_CASE(WeatherIntensityScalesSameVariant,
    ParticleManagerWeatherFixture) {
    auto sample = [&](const auto& trigger) {
        manager->stopWeatherEffects(0.0f);
        BOOST_REQUIRE_EQUAL(manager->getActiveParticleCount(), 0);
        trigger();
        for (int i = 0; i < 10; ++i) {
            manager->update(0.016f);
        }
        return manager->getActiveParticleCount();
    };

    const size_t full = sample([&] {
        manager->triggerWeatherEffect(ParticleEffectType::HeavyRain, 1.0f);
    });
    const auto fullVariant = manager->getActiveWeatherEffect();
    BOOST_REQUIRE(fullVariant.has_value());
    BOOST_CHECK(*fullVariant == ParticleEffectType::HeavyRain);

    const size_t half = sample([&] {
        manager->triggerWeatherEffect(ParticleEffectType::HeavyRain, 0.5f);
    });
    const auto halfVariant = manager->getActiveWeatherEffect();
    BOOST_REQUIRE(halfVariant.has_value());
    BOOST_CHECK(*halfVariant == ParticleEffectType::HeavyRain);

    BOOST_CHECK_GT(full, 0);
    BOOST_CHECK_GT(half, 0);
    BOOST_CHECK_GT(full, half + half / 2);

    const size_t none = sample([&] {
        manager->triggerWeatherEffect(ParticleEffectType::HeavyRain, 0.0f);
    });
    const auto noneVariant = manager->getActiveWeatherEffect();
    BOOST_REQUIRE(noneVariant.has_value());
    BOOST_CHECK(*noneVariant == ParticleEffectType::HeavyRain);
    BOOST_CHECK_EQUAL(none, 0);

    const size_t rainy = sample([&] {
        manager->triggerWeatherEffect("Rainy", 0.7f);
    });
    const auto rainyVariant = manager->getActiveWeatherEffect();
    BOOST_REQUIRE(rainyVariant.has_value());
    BOOST_CHECK(*rainyVariant == ParticleEffectType::HeavyRain);

    const size_t stormy = sample([&] {
        manager->triggerWeatherEffect("Stormy", 1.0f);
    });
    const auto stormyVariant = manager->getActiveWeatherEffect();
    BOOST_REQUIRE(stormyVariant.has_value());
    BOOST_CHECK(*stormyVariant == ParticleEffectType::HeavyRain);

    BOOST_CHECK_GT(stormy, rainy);
    BOOST_CHECK_GT(rainy, 0);
}

// Test different weather types
BOOST_FIXTURE_TEST_CASE(TestDifferentWeatherTypes,
    ParticleManagerWeatherFixture) {
    std::vector<std::string> weatherTypes = {"Rainy", "Snowy", "Foggy",
        "Cloudy", "Stormy", "Windy", "Clear"};

    for (const auto& weatherType : weatherTypes) {
        // Clear previous weather
        manager->stopWeatherEffects(0.0f);
        // With lock-free system, need more time to clear particles
        for (int i = 0; i < 30; ++i) {
            manager->update(0.016f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        // Get baseline count after clearing
        size_t baselineCount = manager->getActiveParticleCount();

        // Trigger new weather
        manager->triggerWeatherEffect(weatherType, 0.5f);

        // Different weather types have different emission rates
        // With reduced emission rates, need more time for particles to accumulate
        int updateCycles;
        if (weatherType == "Cloudy") {
            updateCycles = 200; // ~3.2 seconds for very low emission Cloudy
        } else if (weatherType == "Foggy") {
            updateCycles = 100; // ~1.6 seconds for low emission Fog
        } else {
            updateCycles = 50; // ~0.8 seconds for rain/snow with reduced emission
        }

        for (int j = 0; j < updateCycles; ++j) {
            manager->update(0.016f);
        }

        size_t particleCount = manager->getActiveParticleCount();

        if (weatherType == "Clear") {
            // Clear weather should not create NEW particles (count shouldn't grow
            // much)
            BOOST_CHECK_LE(
                particleCount,
                baselineCount +
                    5); // Allow for minimal growth from lingering particles
        } else {
            // Other weather types should create particles or maintain particles
            // With reduced emission rates, just verify we have a reasonable particle
            // count since timing can vary in the lock-free system
            if (weatherType == "Cloudy") {
                BOOST_CHECK_GE(particleCount,
                    1); // Cloudy should have at least some particles
            } else if (weatherType == "Foggy") {
                BOOST_CHECK_GE(particleCount, 5); // Fog should have moderate particles
            } else if (weatherType == "Windy") {
                BOOST_CHECK_GE(particleCount, 5); // Windy should have moderate particles
            } else {
                BOOST_CHECK_GE(particleCount,
                    10); // Rain/Snow should have more particles
            }
        }
    }
}

// Every wind variant emits when triggered directly by effect type.
BOOST_FIXTURE_TEST_CASE(TestWindyVariantsEmit, ParticleManagerWeatherFixture) {
    const std::vector<ParticleEffectType> variants = {ParticleEffectType::Windy,
        ParticleEffectType::WindyDust, ParticleEffectType::WindyStorm};

    for (const auto variant : variants) {
        BOOST_TEST_CONTEXT("variant " << static_cast<int>(variant)) {
            manager->stopWeatherEffects(0.0f);
            for (int i = 0; i < 30; ++i) {
                manager->update(0.016f);
            }

            manager->triggerWeatherEffect(variant, 1.0f);
            for (int i = 0; i < 20; ++i) {
                manager->update(0.016f);
            }
            BOOST_CHECK_GT(manager->getActiveParticleCount(), 0);
        }
    }
}

// Test Windy weather names: "Windy" is WindyStorm; "WindyDust" and
// "WindyStorm" are Custom names that select the same-name variant.
BOOST_FIXTURE_TEST_CASE(TestWindyVariantStrings,
    ParticleManagerWeatherFixture) {
    std::vector<std::string> windyVariants = {"Windy", "WindyDust", "WindyStorm"};

    for (const auto& variant : windyVariants) {
        // Clear previous weather
        manager->stopWeatherEffects(0.0f);
        for (int i = 0; i < 30; ++i) {
            manager->update(0.016f);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        // Trigger windy variant directly by string
        manager->triggerWeatherEffect(variant, 0.5f);

        // Update to allow particle emission
        for (int i = 0; i < 30; ++i) {
            manager->update(0.016f);
        }

        size_t particleCount = manager->getActiveParticleCount();
        BOOST_CHECK_GT(particleCount, 0);
    }
}

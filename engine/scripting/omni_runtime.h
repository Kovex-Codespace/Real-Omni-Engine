#pragma once
// Prototype runtime header for the old omnic prototype. The decided
// Omni Script grammar (docs/OMNI_SCRIPT.md) is not implemented yet;
// this header is not part of the build.
#include <iostream>
#include <cmath>
#include <stdint.h>

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Entity {
    uint32_t id = 0;
    Vec3 pos;
    Vec3 vel;
    bool active = true;
};

// 組み込み数学ヘルパー
inline float lerp(float a, float b, float t) { return a + t * (b - a); }
inline float clamp(float v, float min, float max) { return (v < min) ? min : ((v > max) ? max : v); }

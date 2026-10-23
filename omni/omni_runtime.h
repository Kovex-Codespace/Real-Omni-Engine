#pragma once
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

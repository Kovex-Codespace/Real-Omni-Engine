#include "../include/roe_api.h"
#include <iostream>
#include <vector>
#include <string>
#include <cmath>

struct PhysicsBody {
    bool enabled = false;
    float mass = 1.0f;
    float bounciness = 0.5f;
    float vx = 0.0f, vy = 0.0f, vz = 0.0f;
};

struct Actor {
    uint32_t id;
    std::string name;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    PhysicsBody physics;
};

static std::vector<Actor> g_Actors;
static const float GRAVITY = -9.8f;

extern "C" {

void Roe_Initialize(void) {
    g_Actors.clear();
    std::cout << "==================================================" << std::endl;
    std::cout << "  [ROE Native C++20] Engine Core Initialized.     " << std::endl;
    std::cout << "==================================================" << std::endl;
}

void Roe_Shutdown(void) {
    std::cout << "[ROE Native C++20] Engine Shutting down cleanly." << std::endl;
    g_Actors.clear();
}

uint32_t Roe_CreateActor(const char* name, float x, float y, float z) {
    uint32_t id = static_cast<uint32_t>(g_Actors.size() + 1);
    Actor a;
    a.id = id;
    a.name = name ? name : "Actor";
    a.x = x; a.y = y; a.z = z;
    g_Actors.push_back(a);
    std::cout << "[ROE C++] Created Actor '" << a.name << "' (ID: " << id 
              << ") at (" << x << ", " << y << ", " << z << ")" << std::endl;
    return id;
}

void Roe_SetActorPosition(uint32_t id, float x, float y, float z) {
    if (id > 0 && id <= g_Actors.size()) {
        g_Actors[id - 1].x = x;
        g_Actors[id - 1].y = y;
        g_Actors[id - 1].z = z;
    }
}

void Roe_GetActorPosition(uint32_t id, float* x, float* y, float* z) {
    if (id > 0 && id <= g_Actors.size()) {
        *x = g_Actors[id - 1].x;
        *y = g_Actors[id - 1].y;
        *z = g_Actors[id - 1].z;
    }
}

void Roe_EnablePhysics(uint32_t id, float mass, float bounciness) {
    if (id > 0 && id <= g_Actors.size()) {
        g_Actors[id - 1].physics.enabled = true;
        g_Actors[id - 1].physics.mass = (mass > 0.0f) ? mass : 1.0f;
        g_Actors[id - 1].physics.bounciness = bounciness;
        std::cout << "[ROE C++] Physics enabled for Actor " << id << " (Mass: " << mass << ")" << std::endl;
    }
}

void Roe_ApplyForce(uint32_t id, float fx, float fy, float fz) {
    if (id > 0 && id <= g_Actors.size()) {
        auto& p = g_Actors[id - 1].physics;
        if (p.enabled) {
            p.vx += fx / p.mass;
            p.vy += fy / p.mass;
            p.vz += fz / p.mass;
        }
    }
}

void Roe_Tick(float deltaTime) {
    for (auto& a : g_Actors) {
        if (a.physics.enabled) {
            // 重力加速度
            a.physics.vy += GRAVITY * deltaTime;
            a.x += a.physics.vx * deltaTime;
            a.y += a.physics.vy * deltaTime;
            a.z += a.physics.vz * deltaTime;

            // 地面（Y=0）との衝突と跳ね返り
            if (a.y <= 0.0f) {
                a.y = 0.0f;
                if (a.physics.vy < -0.5f) {
                    a.physics.vy = -a.physics.vy * a.physics.bounciness;
                } else {
                    a.physics.vy = 0.0f;
                }
            }
        }
    }
}

}

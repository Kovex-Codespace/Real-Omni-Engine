#include "roe_core.h"
#include <iostream>
#include <vector>

// ゼロ・アロケーション＆CPUキャッシュライン最適化されたコンポーネント構造
struct TransformComponent {
    float x, y, z;
};

struct VelocityComponent {
    float vx, vy, vz;
};

// エンティティの全データをメモリ上に連続配置（UnityのMonoBehaviourの弱点を克服）
class Registry {
public:
    std::vector<TransformComponent> transforms;
    std::vector<VelocityComponent> velocities;

    void Spawn(uint32_t count) {
        transforms.resize(transforms.size() + count);
        velocities.resize(velocities.size() + count);

        for (size_t i = transforms.size() - count; i < transforms.size(); ++i) {
            transforms[i] = { 0.0f, 0.0f, 0.0f };
            velocities[i] = { 1.0f, 0.5f, 0.2f }; // 初期速度
        }
    }

    void Update(float dt) {
        // CPUのSIMD並列化やキャッシュヒットが最大化されるループ
        const size_t size = transforms.size();
        TransformComponent* __restrict pos = transforms.data();
        const VelocityComponent* __restrict vel = velocities.data();

        #pragma omp simd
        for (size_t i = 0; i < size; ++i) {
            pos[i].x += vel[i].vx * dt;
            pos[i].y += vel[i].vy * dt;
            pos[i].z += vel[i].vz * dt;
        }
    }
};

static Registry g_Registry;
static bool g_isRunning = false;

extern "C" {

void Roe_Initialize(void) {
    g_isRunning = true;
    std::cout << "[ROE Core] Engine Online. High-Performance ECS Ready." << std::endl;
}

void Roe_Shutdown(void) {
    g_Registry.transforms.clear();
    g_Registry.velocities.clear();
    g_isRunning = false;
    std::cout << "[ROE Core] Engine Shutdown Cleanly." << std::endl;
}

const char* Roe_GetEngineVersion(void) {
    return "0.2.0-ecs";
}

void Roe_ECS_SpawnEntities(uint32_t count) {
    g_Registry.Spawn(count);
}

void Roe_ECS_UpdateSystems(float delta_time) {
    g_Registry.Update(delta_time);
}

uint32_t Roe_ECS_GetEntityCount(void) {
    return static_cast<uint32_t>(g_Registry.transforms.size());
}

}

#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// エンジン基本
void Roe_Initialize(void);
void Roe_Shutdown(void);
const char* Roe_GetEngineVersion(void);

// === 超高速ECS API ===
// 指定した数のエンティティ（オブジェクト）を一括生成
void Roe_ECS_SpawnEntities(uint32_t count);

// 全エンティティの物理・移動計算をキャッシュ効率最優先で一括更新
void Roe_ECS_UpdateSystems(float delta_time);

// 生きているエンティティ数を取得
uint32_t Roe_ECS_GetEntityCount(void);

#ifdef __cplusplus
}
#endif

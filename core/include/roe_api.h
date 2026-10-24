#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// エンジンライフサイクル
void Roe_Initialize(void);
void Roe_Shutdown(void);

// アクタ・エンティティ管理
uint32_t Roe_CreateActor(const char* name, float x, float y, float z);
void Roe_SetActorPosition(uint32_t id, float x, float y, float z);
void Roe_GetActorPosition(uint32_t id, float* x, float* y, float* z);

// 物理演算（RigidBody）
void Roe_EnablePhysics(uint32_t id, float mass, float bounciness);
void Roe_ApplyForce(uint32_t id, float fx, float fy, float fz);

// シミュレーション更新（物理・ロジックの1フレーム実行）
void Roe_Tick(float deltaTime);

#ifdef __cplusplus
}
#endif

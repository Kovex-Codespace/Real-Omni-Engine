#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// エンジン起動
void Roe_Initialize(void);

// 毎フレーム更新（UnityでいうUpdate、UE5のTick）
void Roe_Update(float delta_time);

// エンジン終了
void Roe_Shutdown(void);

// エンジン情報を取得
const char* Roe_GetEngineVersion(void);

#ifdef __cplusplus
}
#endif

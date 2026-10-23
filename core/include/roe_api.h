#ifndef ROE_API_H
#define ROE_API_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// キーコード定義（C言語enum）
typedef enum {
    ROE_KEY_NONE = 0,
    ROE_KEY_W = 1,
    ROE_KEY_A = 2,
    ROE_KEY_S = 3,
    ROE_KEY_D = 4
} RoeKey;

// === C言語 公開API ===
// キーが押されているかチェック
bool roe_is_key_down(RoeKey key);

// キー入力をエンジンへ送信
void roe_set_key_state(RoeKey key, bool is_pressed);

#ifdef __cplusplus
}
#endif

#endif // ROE_API_H

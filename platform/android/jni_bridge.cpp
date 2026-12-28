#include <jni.h>
#include "../../engine/core/include/roe_api.h"

extern "C" {

// キー番号: W=0, S=1, A=2, D=3, Space=4, Shift=5, Ctrl=6, E=7, Q=8, Escape=9 (engine/core/include/roe_api.h の RoeKey)

JNIEXPORT void JNICALL
Java_com_realomni_engine_RoeEngine_nativeSetKeyState(JNIEnv* env, jobject thiz, jint key, jboolean isPressed) {
    roe_set_key_state(static_cast<RoeKey>(key), isPressed);
}

JNIEXPORT void JNICALL
Java_com_realomni_engine_RoeEngine_nativeUpdate(JNIEnv* env, jobject thiz, jfloat dt) {
    // Androidのサーフェス更新（原型: Roe_Tick はまだ呼んでいない）
}

}

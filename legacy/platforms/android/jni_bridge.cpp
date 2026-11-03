#include <jni.h>
#include "../../core/include/roe_api.h"

extern "C" {

JNIEXPORT void JNICALL
Java_com_realomni_engine_RoeEngine_nativeSetKeyState(JNIEnv* env, jobject thiz, jint key, jboolean isPressed) {
    roe_set_key_state(static_cast<RoeKey>(key), isPressed);
}

JNIEXPORT void JNICALL
Java_com_realomni_engine_RoeEngine_nativeUpdate(JNIEnv* env, jobject thiz, jfloat dt) {
    // Androidのサーフェス更新
}

}

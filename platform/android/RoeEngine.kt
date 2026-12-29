package com.realomni.engine

// Bridge prototype by design, not part of the build and not verified on
// a real device. Omni Script (*.omni) is the main scripting language;
// see docs/OMNI_SCRIPT.md. Android comes after Windows/Mac/Linux.

class RoeEngine {
    companion object {
        init {
            // C++コアライブラリ (libroe_core.so) をロード
            System.loadLibrary("roe_core")
        }
    }

    // C言語APIへ繋がるJNIネイティブ関数
    // キー番号: W=0, S=1, A=2, D=3, Space=4, Shift=5, Ctrl=6, E=7, Q=8, Escape=9 (engine/core/include/roe_api.h の RoeKey)
    external fun nativeSetKeyState(key: Int, isPressed: Boolean)
    external fun nativeUpdate(deltaTime: Float)

    fun onTouchEvent(key: Int, isDown: Boolean) {
        nativeSetKeyState(key, isDown)
    }
}

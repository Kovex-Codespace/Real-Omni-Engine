package com.realomni.engine

class RoeEngine {
    companion object {
        init {
            // C++コアライブラリ (libroe_core.so) をロード
            System.loadLibrary("roe_core")
        }
    }

    // C言語APIへ繋がるJNIネイティブ関数
    external fun nativeSetKeyState(key: Int, isPressed: Boolean)
    external fun nativeUpdate(deltaTime: Float)

    fun onTouchEvent(key: Int, isDown: Boolean) {
        nativeSetKeyState(key, isDown)
    }
}

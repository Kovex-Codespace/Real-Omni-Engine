import Foundation

// C言語API (roe_api.h) をSwiftから直接叩くクラス
public class RoeEngine {
    public init() {
        print("[Swift Bridge] Initializing Real Omni Engine for Apple Platform (Metal/Cocoa)...")
    }

    // iOS/macOSのタッチやキー入力をC言語APIに渡す
    // キー番号: W=0, S=1, A=2, D=3, Space=4, Shift=5, Ctrl=6, E=7, Q=8, Escape=9 (engine/core/include/roe_api.h の RoeKey)
    public func sendKey(key: Int32, isPressed: Bool) {
        // C言語の roe_set_key_state を直接呼び出し
        roe_set_key_state(RoeKey(key), isPressed)
    }

    public func update(deltaTime: Float) {
        // Swift側のフレームループからC++コアを回す（原型: Roe_Tick はまだ呼んでいない）
    }
}

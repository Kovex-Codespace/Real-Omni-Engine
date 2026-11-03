import Foundation

// C言語API (roe_api.h) をSwiftから直接叩くクラス
public class RoeEngine {
    public init() {
        print("[Swift Bridge] Initializing Real Omni Engine for Apple Platform (Metal/Cocoa)...")
    }

    // iOS/macOSのタッチやキー入力をC言語APIに渡す
    public func sendKey(key: Int32, isPressed: Bool) {
        // C言語の roe_set_key_state を直接呼び出し
        roe_set_key_state(RoeKey(key), isPressed)
    }

    public func update(deltaTime: Float) {
        // Swift側のフレームループからC++コアを回す
    }
}

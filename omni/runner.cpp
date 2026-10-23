#include <iostream>
#include <dlfcn.h>
#include <thread>
#include <chrono>

struct Entity {
    float pos_x = 0.0f;
    float pos_y = 0.0f;
};

typedef void (*OmniUpdateFn)(Entity*, float);

int main() {
    std::cout << "==================================================" << std::endl;
    std::cout << "    Real Omni Engine - Native OmniScript Runner    " << std::endl;
    std::cout << "==================================================" << std::endl;

    // 1. コンパイルされた独自言語ライブラリをロード (Hot-Reload対応の仕組み)
    void* handle = dlopen("./build/libplayer.so", RTLD_NOW);
    if (!handle) {
        std::cerr << "Failed to load script: " << dlerror() << std::endl;
        return 1;
    }

    // 関数のポインタを取得
    OmniUpdateFn omni_update = (OmniUpdateFn)dlsym(handle, "omni_update");
    if (!omni_update) {
        std::cerr << "Function not found: " << dlerror() << std::endl;
        return 1;
    }

    Entity player;
    std::cout << "[ROE Engine] Running player.omni at 100% C++ Native Speed!\n" << std::endl;

    // 2. ゲームループ（5フレーム実行）
    for (int frame = 1; frame <= 5; ++frame) {
        omni_update(&player, 0.016f); // 60FPS相当 (16ms)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    dlclose(handle);
    std::cout << "\n[ROE Engine] OmniScript finished successfully without VM or GC!" << std::endl;
    return 0;
}

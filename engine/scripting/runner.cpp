#include "omni_runtime.h"
#include <iostream>
#include <dlfcn.h>
#include <thread>
#include <chrono>

typedef void (*InitFn)(Entity*);
typedef void (*UpdateFn)(Entity*, float);

int main() {
    std::cout << "========================================================" << std::endl;
    std::cout << "   Real Omni Engine - OmniScript v1.0 Native Runtime    " << std::endl;
    std::cout << "========================================================" << std::endl;

    void* handle = dlopen("./build/libplayer.so", RTLD_NOW);
    if (!handle) {
        std::cerr << "Script Load Failed: " << dlerror() << std::endl;
        return 1;
    }

    auto init_fn = (InitFn)dlsym(handle, "omni_init");
    auto update_fn = (UpdateFn)dlsym(handle, "omni_update");

    Entity player;
    player.id = 1;

    // 1. init()
    init_fn(&player);

    std::cout << "\n[Engine] Starting Game Loop (Simulating 10 frames)...\n" << std::endl;

    // 2. update(dt)
    for (int frame = 1; frame <= 10; ++frame) {
        update_fn(&player, 0.05f);
        std::cout << " Frame " << frame << " -> Pos: (" << player.pos.x << ", " << player.pos.y << ", " << player.pos.z << ")" << std::endl;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }

    dlclose(handle);

    std::cout << "\n========================================================" << std::endl;
    std::cout << "   OmniScript v1.0 Execution Complete! 100% C++ Native  " << std::endl;
    std::cout << "========================================================" << std::endl;
    return 0;
}

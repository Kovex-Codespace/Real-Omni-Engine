#include "../include/roe_api.h"

#include <array>

namespace {
std::array<bool, 10> g_keyStates{};
}

extern "C" {

void roe_reset_key_states(void) {
    g_keyStates.fill(false);
}

bool roe_is_key_down(RoeKey key) {
    const int index = static_cast<int>(key);
    if (index < 0 || index >= static_cast<int>(g_keyStates.size())) {
        return false;
    }
    return g_keyStates[static_cast<std::size_t>(index)];
}

void roe_set_key_state(RoeKey key, bool is_pressed) {
    const int index = static_cast<int>(key);
    if (index < 0 || index >= static_cast<int>(g_keyStates.size())) {
        return;
    }
    g_keyStates[static_cast<std::size_t>(index)] = is_pressed;
}

} // extern "C"

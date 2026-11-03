#include "../include/roe_api.h"
#include <iostream>

static bool g_keys[10] = { false };

extern "C" {

bool roe_is_key_down(RoeKey key) {
    if (key >= 0 && key < 10) {
        return g_keys[key];
    }
    return false;
}

void roe_set_key_state(RoeKey key, bool is_pressed) {
    if (key >= 0 && key < 10) {
        g_keys[key] = is_pressed;
    }
}

}

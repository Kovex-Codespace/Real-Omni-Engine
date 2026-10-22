#include "roe_core.h"
#include <iostream>
#include <string>

static const std::string ENGINE_NAME = "Real Omni Engine (ROE)";
static const std::string VERSION = "0.1.0-alpha";
static bool g_isRunning = false;

extern "C" {

void Roe_Initialize(void) {
    g_isRunning = true;
    std::cout << "========================================" << std::endl;
    std::cout << "  [ROE Core] Initialized successfully!" << std::endl;
    std::cout << "  Engine : " << ENGINE_NAME << std::endl;
    std::cout << "  Version: " << VERSION << std::endl;
    std::cout << "  Concept: Unity-speed + UE5-visuals" << std::endl;
    std::cout << "========================================" << std::endl;
}

void Roe_Update(float delta_time) {
    if (!g_isRunning) return;
    std::cout << "[ROE Core] Tick | DeltaTime: " << delta_time << "s" << std::endl;
}

void Roe_Shutdown(void) {
    std::cout << "[ROE Core] Shutting down engine..." << std::endl;
    g_isRunning = false;
    std::cout << "[ROE Core] Cleanup complete. Goodbye!" << std::endl;
}

const char* Roe_GetEngineVersion(void) {
    return VERSION.c_str();
}

}

#include "../omni/omni_runtime.h"
#include "../core/include/roe_api.h"
#include <iostream>
#include <cmath>
#include <string>
#include <sstream>
#include <dlfcn.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

typedef void (*InitFn)(Entity*);
typedef void (*UpdateFn)(Entity*, float);

int main() {
    void* core_handle = dlopen("./build/libroe_core.so", RTLD_NOW | RTLD_GLOBAL);
    void* script_handle = dlopen("./build/libplayer.so", RTLD_NOW);

    if (!script_handle) {
        std::cerr << "Load error: " << dlerror() << std::endl;
        return 1;
    }

    auto init_fn = (InitFn)dlsym(script_handle, "omni_init");
    auto update_fn = (UpdateFn)dlsym(script_handle, "omni_update");

    Entity player;
    init_fn(&player);

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR | SO_REUSEPORT, &opt, sizeof(opt));

    sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(8080);

    bind(server_fd, (struct sockaddr*)&address, sizeof(address));
    listen(server_fd, 10);

    std::cout << "\n========================================================" << std::endl;
    std::cout << "  [ROE C-API ENGINE] Running on Port 8080! Controls: W A S D " << std::endl;
    std::cout << "========================================================" << std::endl;

    float angle = 0.0f;
    char buffer[1024] = {0};

    while (true) {
        int new_socket = accept(server_fd, NULL, NULL);
        if (new_socket < 0) continue;

        read(new_socket, buffer, 1024);
        std::string req(buffer);

        // キー入力URLをパース (/key?w=1 等)
        if (req.find("GET /key?w=1") != std::string::npos) roe_set_key_state(ROE_KEY_W, true);
        else if (req.find("GET /key?w=0") != std::string::npos) roe_set_key_state(ROE_KEY_W, false);
        if (req.find("GET /key?s=1") != std::string::npos) roe_set_key_state(ROE_KEY_S, true);
        else if (req.find("GET /key?s=0") != std::string::npos) roe_set_key_state(ROE_KEY_S, false);
        if (req.find("GET /key?a=1") != std::string::npos) roe_set_key_state(ROE_KEY_A, true);
        else if (req.find("GET /key?a=0") != std::string::npos) roe_set_key_state(ROE_KEY_A, false);
        if (req.find("GET /key?d=1") != std::string::npos) roe_set_key_state(ROE_KEY_D, true);
        else if (req.find("GET /key?d=0") != std::string::npos) roe_set_key_state(ROE_KEY_D, false);

        // OmniScript による座標更新
        update_fn(&player, 0.05f);
        angle += 0.03f;

        // HTML & Canvas レンダラー
        std::stringstream html;
        html << "<!DOCTYPE html><html><head><meta charset='utf-8'>"
             << "<title>Real Omni Engine - C-API Interactive</title>"
             << "<style>body{background:#0d1117;color:#c9d1d9;font-family:sans-serif;display:flex;flex-direction:column;align-items:center;justify-content:center;height:100vh;margin:0;user-select:none;}"
             << "canvas{background:#161b22;border:2px solid #58a6ff;border-radius:8px;box-shadow:0 0 25px rgba(88,166,255,0.2);}"
             << ".hud{color:#58a6ff;font-size:20px;font-weight:bold;margin-bottom:10px;}"
             << ".controls{margin-top:15px;color:#7ee787;font-family:monospace;}</style></head><body>"
             << "<div class='hud'>[Real Omni Engine] Pure C-API Architecture</div>"
             << "<canvas id='c' width='400' height='300'></canvas>"
             << "<div class='controls'>🎮 Keyboard: [W] [A] [S] [D] to Move!</div>"
             << "<script>"
             << "const canvas = document.getElementById('c'); const ctx = canvas.getContext('2d');"
             << "let px = " << player.pos.x << ", py = " << player.pos.y << ", angle = " << angle << ";"
             << "function draw() {"
             << "  ctx.clearRect(0,0,400,300);"
             << "  ctx.save(); ctx.translate(200 + px * 20, 150 + py * 20); ctx.rotate(angle);"
             << "  ctx.strokeStyle = '#58a6ff'; ctx.lineWidth = 3; ctx.strokeRect(-35, -35, 70, 70);"
             << "  ctx.fillStyle = '#1f6feb'; ctx.fillRect(-25, -25, 50, 50);"
             << "  ctx.restore();"
             << "}"
             << "draw();"
             << "window.onkeydown = e => { const k = e.key.toLowerCase(); if('wasd'.includes(k)) fetch('/key?' + k + '=1'); };"
             << "window.onkeyup = e => { const k = e.key.toLowerCase(); if('wasd'.includes(k)) fetch('/key?' + k + '=0'); };"
             << "setTimeout(() => location.reload(), 50);"
             << "</script></body></html>";

        std::string page = html.str();
        std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " 
                             + std::to_string(page.length()) + "\r\n\r\n" + page;

        send(new_socket, response.c_str(), response.length(), 0);
        close(new_socket);
    }

    dlclose(script_handle);
    dlclose(core_handle);
    return 0;
}

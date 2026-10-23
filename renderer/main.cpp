#include "../omni/omni_runtime.h"
#include <iostream>
#include <vector>
#include <cmath>
#include <string>
#include <sstream>
#include <dlfcn.h>
#include <thread>
#include <chrono>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

typedef void (*InitFn)(Entity*);
typedef void (*UpdateFn)(Entity*, float);

const int WIDTH = 80;
const int HEIGHT = 40;

// 3D頂点
struct Point3D { float x, y, z; };

// 3Dキューブの頂点データ
Point3D cubeVertices[8] = {
    {-1, -1, -1}, { 1, -1, -1}, { 1,  1, -1}, {-1,  1, -1},
    {-1, -1,  1}, { 1, -1,  1}, { 1,  1,  1}, {-1,  1,  1}
};

int cubeEdges[12][2] = {
    {0,1}, {1,2}, {2,3}, {3,0},
    {4,5}, {5,6}, {6,7}, {7,4},
    {0,4}, {1,5}, {2,6}, {3,7}
};

std::string renderFrame(const Entity& entity, float angle) {
    char screen[HEIGHT][WIDTH];
    for (int y = 0; y < HEIGHT; ++y)
        for (int x = 0; x < WIDTH; ++x)
            screen[y][x] = ' ';

    // 3D回転＆投影計算
    int projX[8], projY[8];
    float rad = angle;

    for (int i = 0; i < 8; ++i) {
        // 回転
        float x = cubeVertices[i].x * cos(rad) - cubeVertices[i].z * sin(rad);
        float z = cubeVertices[i].x * sin(rad) + cubeVertices[i].z * cos(rad) + 3.5f;
        float y = cubeVertices[i].y + (entity.pos.y - 1.0f); // OmniScriptのY座標を反映

        // 透視投影 (Perspective Projection)
        projX[i] = (int)(WIDTH / 2 + (x / z) * (WIDTH * 0.5f));
        projY[i] = (int)(HEIGHT / 2 + (y / z) * (HEIGHT * 0.8f));
    }

    // 頂点のプロット
    for (int i = 0; i < 8; ++i) {
        if (projX[i] >= 0 && projX[i] < WIDTH && projY[i] >= 0 && projY[i] < HEIGHT)
            screen[projY[i]][projX[i]] = '#';
    }

    // 画面バッファをHTML文字列に変換
    std::stringstream html;
    html << "<!DOCTYPE html><html><head><meta charset='utf-8'>"
         << "<title>Real Omni Engine - 3D View</title>"
         << "<style>body{background:#0d1117;color:#58a6ff;font-family:monospace;display:flex;flex-direction:column;align-items:center;justify-content:center;height:100vh;margin:0;}"
         << "pre{background:#161b22;padding:20px;border-radius:10px;border:1px solid #30363d;font-size:12px;line-height:10px;box-shadow:0 0 20px rgba(0,0,0,0.5);}"
         << ".hud{color:#7ee787;margin-bottom:10px;font-size:16px;}</style>"
         << "<script>setTimeout(() => { location.reload(); }, 33);</script>" // 約30FPSで自動更新
         << "</head><body>"
         << "<div class='hud'>[Real Omni Engine] 3D Renderer Online | Driven by OmniScript</div>"
         << "<div style='color:#8b949e;margin-bottom:15px;'>Entity X: " << entity.pos.x << " | Entity Y (Wave): " << entity.pos.y << "</div>"
         << "<pre>";

    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH; ++x) {
            html << screen[y][x];
        }
        html << "\n";
    }

    html << "</pre></body></html>";
    return html.str();
}

int main() {
    // 1. OmniScriptライブラリのロード
    void* handle = dlopen("./build/libplayer.so", RTLD_NOW);
    if (!handle) {
        std::cerr << "Script load error: " << dlerror() << std::endl;
        return 1;
    }
    auto init_fn = (InitFn)dlsym(handle, "omni_init");
    auto update_fn = (UpdateFn)dlsym(handle, "omni_update");

    Entity player;
    init_fn(&player);

    // 2. 超軽量Webサーバー（ポート8080）の準備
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
    std::cout << "  [ROE 3D] Real-time 3D Engine is RUNNING on Port 8080!  " << std::endl;
    std::cout << "========================================================" << std::endl;

    float angle = 0.0f;

    // Webリクエストを受けて3D画面を配信するループ
    while (true) {
        int new_socket = accept(server_fd, NULL, NULL);
        if (new_socket < 0) continue;

        // OmniScriptでプレイヤーの座標を更新
        update_fn(&player, 0.033f);
        angle += 0.05f;

        // 3Dレンダリング
        std::string frameHtml = renderFrame(player, angle);

        std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " 
                             + std::to_string(frameHtml.length()) + "\r\n\r\n" + frameHtml;

        send(new_socket, response.c_str(), response.length(), 0);
        close(new_socket);
    }

    dlclose(handle);
    return 0;
}

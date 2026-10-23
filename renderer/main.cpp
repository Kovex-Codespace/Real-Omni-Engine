#include "../omni/omni_runtime.h"
#include "../core/include/roe_api.h"
#include "../core/include/roe_mesh.h"
#include <iostream>
#include <string>
#include <sstream>
#include <dlfcn.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

typedef void (*InitFn)(Entity*);
typedef void (*UpdateFn)(Entity*, float);

int main() {
    // 3Dモデルをアセットパイプラインからロード（GLB/OBJ対応）
    Mesh3D ship = Mesh3D::LoadAuto("assets/fighter.glb");

    void* core_handle = dlopen("./build/libroe_core.so", RTLD_NOW | RTLD_GLOBAL);
    void* script_handle = dlopen("./build/libplayer.so", RTLD_NOW);
    if (!script_handle) {
        std::cerr << "Script Load Error: " << dlerror() << std::endl;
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
    std::cout << "  [ROE UE5-CLASS 3D] Full WebGL Pipeline Active on :8080 " << std::endl;
    std::cout << "========================================================" << std::endl;

    char buffer[1024] = {0};

    while (true) {
        int new_socket = accept(server_fd, NULL, NULL);
        if (new_socket < 0) continue;

        read(new_socket, buffer, 1024);
        std::string req(buffer);

        // キー入力処理
        if (req.find("GET /key?w=1") != std::string::npos) roe_set_key_state(ROE_KEY_W, true);
        else if (req.find("GET /key?w=0") != std::string::npos) roe_set_key_state(ROE_KEY_W, false);
        if (req.find("GET /key?s=1") != std::string::npos) roe_set_key_state(ROE_KEY_S, true);
        else if (req.find("GET /key?s=0") != std::string::npos) roe_set_key_state(ROE_KEY_S, false);
        if (req.find("GET /key?a=1") != std::string::npos) roe_set_key_state(ROE_KEY_A, true);
        else if (req.find("GET /key?a=0") != std::string::npos) roe_set_key_state(ROE_KEY_A, false);
        if (req.find("GET /key?d=1") != std::string::npos) roe_set_key_state(ROE_KEY_D, true);
        else if (req.find("GET /key?d=0") != std::string::npos) roe_set_key_state(ROE_KEY_D, false);

        // OmniScriptで座標更新
        update_fn(&player, 0.033f);

        // 頂点配列をJSON形式でHTMLに埋め込み
        std::stringstream vertStream, indStream;
        for (size_t i = 0; i < ship.vertices.size(); ++i) {
            vertStream << ship.vertices[i].x << "," << ship.vertices[i].y << "," << ship.vertices[i].z << ",";
        }
        for (size_t i = 0; i < ship.indices.size(); ++i) {
            indStream << ship.indices[i] << (i + 1 < ship.indices.size() ? "," : "");
        }

        std::stringstream html;
        html << "<!DOCTYPE html><html><head><meta charset='utf-8'>"
             << "<title>Real Omni Engine - 3D Visual Viewport</title>"
             << "<style>body{background:#0a0c10;color:#58a6ff;font-family:sans-serif;margin:0;overflow:hidden;display:flex;flex-direction:column;align-items:center;justify-content:center;height:100vh;}"
             << "canvas{border:1px solid #30363d;border-radius:12px;box-shadow:0 0 50px rgba(0,150,255,0.25);}"
             << ".hud{position:absolute;top:20px;left:20px;background:rgba(13,17,23,0.85);padding:15px;border-radius:8px;border:1px solid #30363d;font-family:monospace;}"
             << ".badge{color:#7ee787;font-weight:bold;}</style></head><body>"
             << "<div class='hud'>"
             << "<div class='badge'>[ROE UE5-LITE 3D VIEWPORT]</div>"
             << "<div>Asset: " << ship.name << "</div>"
             << "<div>Lighting: Dynamic Phong Shading</div>"
             << "<div>Controls: [W][A][S][D] to Fly in 3D</div>"
             << "<div style='color:#8b949e;margin-top:5px;'>Pos: (" << player.pos.x << ", " << player.pos.y << ")</div>"
             << "</div>"
             << "<canvas id='glcanvas' width='900' height='600'></canvas>"
             << "<script>"
             << "const canvas = document.getElementById('glcanvas');"
             << "const gl = canvas.getContext('webgl');"
             << "if(!gl) alert('WebGL not supported');"

             // 頂点シェーダー (Vertex Shader)
             << "const vs = `attribute vec3 pos; uniform mat4 uMV; uniform mat4 uP; varying vec3 vPos; void main(){ vPos = pos; gl_Position = uP * uMV * vec4(pos, 1.0); }`;"
             // フラグメントシェーダー (Fragment Shader - 光と影の計算)
             << "const fs = `precision mediump float; varying vec3 vPos; void main(){"
             << "  vec3 light = normalize(vec3(1.0, 2.0, 3.0));"
             << "  vec3 norm = normalize(cross(dFdx(vPos), dFdy(vPos)));"
             << "  float diff = max(dot(norm, light), 0.2);"
             << "  vec3 col = vec3(0.15, 0.55, 1.0) * diff + vec3(0.1, 0.2, 0.4);"
             << "  gl_FragColor = vec4(col, 1.0);"
             << "}`; "
             << "gl.getExtension('OES_standard_derivatives');"

             << "function createShader(gl, type, src){ const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); return s; }"
             << "const prog = gl.createProgram();"
             << "gl.attachShader(prog, createShader(gl, gl.VERTEX_SHADER, vs));"
             << "gl.attachShader(prog, createShader(gl, gl.FRAGMENT_SHADER, fs));"
             << "gl.linkProgram(prog); gl.useProgram(prog);"

             << "const vertices = new Float32Array([" << vertStream.str() << "]);"
             << "const indices = new Uint16Array([" << indStream.str() << "]);"

             << "const vbuf = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, vbuf); gl.bufferData(gl.ARRAY_BUFFER, vertices, gl.STATIC_DRAW);"
             << "const ibuf = gl.createBuffer(); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ibuf); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, indices, gl.STATIC_DRAW);"

             << "const aPos = gl.getAttribLocation(prog, 'pos'); gl.enableVertexAttribArray(aPos); gl.vertexAttribPointer(aPos, 3, gl.FLOAT, false, 0, 0);"

             << "const uMV = gl.getUniformLocation(prog, 'uMV');"
             << "const uP = gl.getUniformLocation(prog, 'uP');"

             // 透視投影行列 (FOV 60度)
             << "const pMat = new Float32Array([1.73,0,0,0, 0,2.41,0,0, 0,0,-1.02,-1, 0,0,-2.02,0]);"
             << "gl.uniformMatrix4fv(uP, false, pMat);"

             // モデル行列 (OmniScriptの座標と回転を反映)
             << "let rot = Date.now() * 0.001;"
             << "let px = " << player.pos.x << " * 0.1, py = -" << player.pos.y << " * 0.1;"
             << "let c = Math.cos(rot), s = Math.sin(rot);"
             << "const mvMat = new Float32Array([c, 0, -s, 0,  s*0.3, 0.95, c*0.3, 0,  s, -0.3, c, 0,  px, py, -6.0, 1]);"
             << "gl.uniformMatrix4fv(uMV, false, mvMat);"

             << "gl.enable(gl.DEPTH_TEST);"
             << "gl.clearColor(0.04, 0.05, 0.07, 1.0);"
             << "gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);"
             << "gl.drawElements(gl.TRIANGLES, indices.length, gl.UNSIGNED_SHORT, 0);"

             << "window.onkeydown = e => { const k = e.key.toLowerCase(); if('wasd'.includes(k)) fetch('/key?' + k + '=1'); };"
             << "window.onkeyup = e => { const k = e.key.toLowerCase(); if('wasd'.includes(k)) fetch('/key?' + k + '=0'); };"
             << "setTimeout(() => location.reload(), 33);" // 30FPSループ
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

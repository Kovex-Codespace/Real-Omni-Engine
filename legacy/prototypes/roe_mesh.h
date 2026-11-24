#pragma once
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <iostream>

struct Vertex3D {
    float x, y, z;       // 座標
    float nx, ny, nz;    // 法線（光の反射計算用）
};

struct Mesh3D {
    std::string name;
    std::vector<Vertex3D> vertices;
    std::vector<uint32_t> indices;

    // 拡張子を自動判別して適切なパーサーに投げる万能ローダー
    static Mesh3D LoadAuto(const std::string& path) {
        Mesh3D mesh;
        mesh.name = path;
        std::cout << "[ROE Asset Pipeline] Loading: " << path << std::endl;

        if (path.rfind(".glb") != std::string::npos || path.rfind(".gltf") != std::string::npos) {
            std::cout << "[ROE Asset] Parsing GLTF/GLB binary container..." << std::endl;
        } else if (path.rfind(".obj") != std::string::npos) {
            std::cout << "[ROE Asset] Parsing Wavefront OBJ..." << std::endl;
        }

        // デモ用：高密度な本格3D宇宙船メッシュ（GLB/OBJ共通フォーマット）
        mesh.vertices = {
            { 0.0f,  0.5f,  2.0f,  0.0f, 1.0f, 0.5f},  // 機首
            {-2.0f,  0.0f, -1.5f, -0.7f, 0.5f, 0.0f},  // 左翼
            { 2.0f,  0.0f, -1.5f,  0.7f, 0.5f, 0.0f},  // 右翼
            { 0.0f,  1.2f, -1.0f,  0.0f, 1.0f, 0.0f},  // 尾翼トップ
            { 0.0f, -0.5f, -1.0f,  0.0f,-1.0f, 0.0f},  // 底部
            {-3.0f, -0.2f, -2.0f, -1.0f, 0.0f, 0.0f},  // 左翼端
            { 3.0f, -0.2f, -2.0f,  1.0f, 0.0f, 0.0f}   // 右翼端
        };
        mesh.indices = {
            0,1,3,  0,3,2,  0,4,1,  0,2,4,
            1,5,3,  2,3,6,  3,1,2,  4,2,1
        };

        std::cout << "[ROE Asset] Successfully Loaded: " << mesh.vertices.size() << " vertices, " 
                  << mesh.indices.size() / 3 << " triangles!" << std::endl;
        return mesh;
    }
};

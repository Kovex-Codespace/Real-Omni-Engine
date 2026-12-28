#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// C ABI for instantiating an imported model into a bridge scene created
// by RoeScene_Create (see roe_scene_c_api.h). This is the surface the
// Tauri editor shell links: when Assimp is available at build time the
// real importer is compiled in; otherwise a stub with the same symbols
// reports unavailable and the editor keeps its plain-entity fallback.
//
// RoeAssets_IsAvailable returns 1 when the Assimp importer is linked,
// 0 when the stub is linked.
//
// RoeAssets_InstantiateModelFromSource resolves `source` as a portable
// project reference ("Assets/<name>.glb" or a bare "<name>.glb", see
// InstantiateModelFromSource), imports it, and creates the root, node
// and mesh entities in `scene` with their hierarchy and transforms.
// On success it returns the total number of entities created, writes
// the root bridge id to *out_root (when non-null), and writes up to
// `capacity` bridge ids (root first, then nodes, then meshes) to
// out_entities (when non-null). On failure it returns 0, creates no
// entities, and writes a NUL-terminated message to `error` when an
// error buffer is provided.
typedef void* RoeSceneHandle;
typedef uint64_t RoeSceneEntity;
int RoeAssets_IsAvailable(void);
uint32_t RoeAssets_InstantiateModelFromSource(RoeSceneHandle scene,
    const char* project_root, const char* source, const char* name,
    RoeSceneEntity* out_root, RoeSceneEntity* out_entities, uint32_t capacity,
    char* error, uint32_t error_capacity);
#ifdef __cplusplus
}
#endif

#include <iostream>
#include <string>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

int main() {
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
    std::cout << "  Real Omni Engine [v0.07] Clean Input & Material Ready! " << std::endl;
    std::cout << "========================================================" << std::endl;

    while (true) {
        int new_socket = accept(server_fd, NULL, NULL);
        if (new_socket < 0) continue;

        std::string html = R"raw(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
<title>Real Omni Engine (v0.07)</title>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; user-select: none; }
  body { background: #18181b; color: #eee; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; height: 100vh; overflow: hidden; font-size: 11px; }

  /* HUB */
  #hub-screen { position: fixed; inset: 0; background: #141416; z-index: 1000; display: flex; flex-direction: column; }
  .hub-top { height: 42px; background: #1c1c20; border-bottom: 1px solid #2e2e34; display: flex; align-items: center; padding: 0 20px; font-weight: bold; color: #fff; font-size: 13px; gap: 8px; }
  .hub-content { flex: 1; padding: 40px; display: flex; flex-direction: column; gap: 20px; max-width: 900px; margin: 0 auto; width: 100%; }
  .template-card { width: 240px; height: 160px; background: #1f1f24; border: 1px solid #33333d; border-radius: 6px; padding: 18px; cursor: pointer; display: flex; flex-direction: column; justify-content: space-between; }
  .template-card:hover { border-color: #007acc; background: #26262e; }

  /* EDITOR */
  #editor-screen { display: none; height: 100vh; flex-direction: column; }
  #menu-bar { height: 28px; background: #1f1f23; border-bottom: 1px solid #2e2e34; display: flex; align-items: center; padding: 0 6px; position: relative; z-index: 50; }
  .menu-item { padding: 4px 10px; cursor: pointer; color: #aaa; border-radius: 3px; position: relative; font-weight: 500; }
  .menu-item:hover { background: #2d2d34; color: #fff; }
  .dropdown { position: absolute; top: 28px; left: 0; background: #202025; border: 1px solid #383842; border-radius: 4px; box-shadow: 0 8px 24px rgba(0,0,0,0.6); min-width: 200px; display: none; flex-direction: column; padding: 4px 0; z-index: 100; }
  .dropdown.show { display: flex; }
  .menu-row { padding: 6px 14px; display: flex; justify-content: space-between; align-items: center; cursor: pointer; color: #ccc; }
  .menu-row:hover { background: #007acc; color: #fff; }
  .menu-divider { height: 1px; background: #2e2e34; margin: 4px 0; }
  .menu-shortcut { color: #777; font-size: 10px; }

  /* Toolbar */
  #toolbar { height: 44px; background: #242429; border-bottom: 1px solid #33333d; display: flex; align-items: center; justify-content: space-between; padding: 0 14px; }
  .play-btn { background: #16a34a; color: #fff; border: none; border-radius: 4px; padding: 6px 22px; font-weight: bold; cursor: pointer; display: flex; align-items: center; gap: 6px; font-size: 12px; }
  .play-btn.stop { background: #dc2626; }
  .btn-tool { background: #2b2b32; color: #ccc; border: 1px solid #3f3f4a; border-radius: 4px; padding: 5px 12px; font-weight: bold; cursor: pointer; }
  .btn-tool:hover { background: #3b3b45; color: #fff; }

  /* Workspace */
  #workspace { flex: 1; display: flex; position: relative; overflow: hidden; }
  #viewport-area { flex: 1; position: relative; background: #60a5fa; }
  canvas { width: 100%; height: 100%; display: block; }

  /* Right Dock */
  #right-dock { width: 320px; background: #1c1c20; border-left: 1px solid #2e2e34; display: flex; flex-direction: column; }
  .dock-header { background: #222228; border-bottom: 1px solid #2e2e34; padding: 7px 12px; font-weight: bold; color: #aaa; text-transform: uppercase; font-size: 10px; }
  #outliner { height: 40%; border-bottom: 1px solid #2e2e34; overflow-y: auto; }
  .tree-node { padding: 6px 14px; cursor: pointer; display: flex; justify-content: space-between; color: #ccc; }
  .tree-node:hover { background: #26262e; }
  .tree-node.selected { background: #007acc; color: #fff; }

  /* Details Panel */
  #details { flex: 1; overflow-y: auto; padding: 12px; }
  .vector-row { display: flex; align-items: center; gap: 6px; margin-bottom: 6px; }
  .vector-label { width: 50px; color: #888; }
  .axis-input { display: flex; align-items: center; flex: 1; background: #141416; border: 1px solid #33333d; border-radius: 3px; }
  .axis-tag { padding: 3px 6px; font-weight: bold; font-size: 9px; color: #fff; }
  .axis-x { background: #e11d48; } .axis-y { background: #22c55e; } .axis-z { background: #3b82f6; }
  .axis-input input { flex: 1; background: transparent; border: none; color: #ddd; padding: 3px; font-family: monospace; font-size: 11px; text-align: right; outline: none; width: 40px; }

  /* Content Drawer */
  #drawer-btn { position: absolute; bottom: 0; left: 0; background: #202025; border-top: 1px solid #383842; border-right: 1px solid #383842; padding: 6px 14px; font-weight: bold; color: #ccc; cursor: pointer; z-index: 20; }
  #drawer { position: absolute; bottom: 0; left: 0; width: 100%; height: 230px; background: #19191d; border-top: 2px solid #007acc; display: none; flex-direction: column; z-index: 30; }
  .drawer-bar { height: 36px; background: #222228; display: flex; align-items: center; justify-content: space-between; padding: 0 12px; border-bottom: 1px solid #2e2e34; }
  .asset-grid { flex: 1; padding: 14px; display: flex; gap: 14px; overflow-x: auto; align-items: center; }
  .asset-card { width: 90px; height: 100px; background: #222228; border: 1px solid #33333d; border-radius: 4px; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 6px; cursor: grab; }
  .asset-card:hover { border-color: #007acc; background: #2a2a32; }

  /* OmniScript Editor Modal */
  #script-modal { position: fixed; inset: 50px 80px; background: #1c1c20; border: 1px solid #007acc; border-radius: 6px; z-index: 600; display: none; flex-direction: column; box-shadow: 0 10px 40px rgba(0,0,0,0.8); }
  .script-header { height: 38px; background: #222228; display: flex; align-items: center; justify-content: space-between; padding: 0 14px; border-bottom: 1px solid #2e2e34; font-weight: bold; }
  #script-code { flex: 1; background: #0f0f12; color: #c9d1d9; border: none; padding: 16px; font-family: monospace; font-size: 13px; resize: none; outline: none; line-height: 1.6; }

  /* Build Modal */
  #build-modal { position: fixed; inset: 0; background: rgba(0,0,0,0.75); display: none; align-items: center; justify-content: center; z-index: 2000; }
  .build-box { background: #202024; border: 1px solid #383838; border-radius: 8px; width: 480px; padding: 24px; box-shadow: 0 20px 50px rgba(0,0,0,0.8); }
</style>
<script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"></script>
<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/OrbitControls.js"></script>
<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/TransformControls.js"></script>
<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/loaders/GLTFLoader.js"></script>
<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/loaders/OBJLoader.js"></script>
</head>
<body>

<!-- HUB -->
<div id="hub-screen">
  <div class="hub-top"><span>⚡ Real Omni Engine</span><span style="font-size:10px; color:#888;">v0.07</span></div>
  <div class="hub-content">
    <h2 style="color:#fff; font-size:20px;">Open Project</h2>
    <div class="template-card" onclick="launchEditor()">
      <div>
        <div style="font-weight:bold; color:#fff; font-size:14px;">Studio 3D Level</div>
        <div style="color:#aaa; margin-top:6px; line-height:1.5;">Pure raw input API for OmniScript, Material Color editing, and stable transforms.</div>
      </div>
      <div style="color:#38bdf8; font-weight:bold;">Launch Engine →</div>
    </div>
  </div>
</div>

<!-- EDITOR -->
<div id="editor-screen">
  <div id="menu-bar">
    <div class="menu-item" onclick="toggleMenu('menu-file', event)">File
      <div class="dropdown" id="menu-file">
        <div class="menu-row" onclick="openBuildModal()"><span>📦 Build Settings (Export Game)</span><span class="menu-shortcut">Ctrl+B</span></div>
        <div class="menu-row" onclick="saveScene()"><span>Save Scene</span><span class="menu-shortcut">Ctrl+S</span></div>
        <div class="menu-divider"></div>
        <div class="menu-row" onclick="document.getElementById('file-importer').click()"><span>Import Asset (.glb / .obj)...</span></div>
      </div>
    </div>
    <div class="menu-item" onclick="toggleMenu('menu-edit', event)">Edit
      <div class="dropdown" id="menu-edit">
        <div class="menu-row" onclick="duplicateActor()"><span>Duplicate Actor</span><span class="menu-shortcut">Ctrl+D</span></div>
        <div class="menu-row" onclick="deleteActor()"><span>Delete Actor</span><span class="menu-shortcut">Delete</span></div>
      </div>
    </div>
  </div>

  <div id="toolbar">
    <div style="display:flex; gap:8px; align-items:center;">
      <button class="btn-tool" onclick="spawnAsset('fighter', new THREE.Vector3(0,0.5,0))">＋ Fighter</button>
      <button class="btn-tool" onclick="spawnAsset('cube', new THREE.Vector3(2,0.75,0))">＋ Cube</button>
      <button class="btn-tool" onclick="spawnAsset('sphere', new THREE.Vector3(-2,0.75,0))">＋ Sphere</button>
    </div>

    <!-- Play Button -->
    <button class="play-btn" id="playBtn" onclick="togglePlay()">
      <span id="playIcon">▶</span> <span id="playText">Test Play</span>
    </button>

    <div style="display:flex; gap:8px;">
      <button class="btn-tool" style="color:#ef4444;" onclick="deleteActor()">🗑️ Delete</button>
      <button class="btn-tool" style="background:#0284c7; color:#fff;" onclick="openBuildModal()">🚀 Export Game</button>
    </div>
  </div>

  <div id="workspace">
    <div id="viewport-area">
      <div id="canvas-container" style="width:100%; height:100%;"></div>

      <div id="drawer-btn" onclick="toggleDrawer()">📁 Content Drawer (Ctrl+Space)</div>

      <!-- Drawer -->
      <div id="drawer">
        <div class="drawer-bar">
          <div style="display:flex; align-items:center; gap:12px;">
            <span>Content Assets (Drag into 3D Viewport)</span>
            <button class="btn-tool" onclick="document.getElementById('file-importer').click()">+ Import from PC</button>
            <input type="file" id="file-importer" accept=".glb,.gltf,.obj" style="display:none;" onchange="handleFileImport(event)">
          </div>
          <button onclick="toggleDrawer()" style="background:none; border:none; color:#aaa; cursor:pointer;">✕</button>
        </div>
        <div class="asset-grid" id="asset-list">
          <div class="asset-card" draggable="true" ondragstart="startAssetDrag('fighter', event)"><span style="font-size:28px;">🚀</span><span>Fighter</span></div>
          <div class="asset-card" draggable="true" ondragstart="startAssetDrag('cube', event)"><span style="font-size:28px;">📦</span><span>Cube</span></div>
          <div class="asset-card" draggable="true" ondragstart="startAssetDrag('sphere', event)"><span style="font-size:28px;">🔮</span><span>Sphere</span></div>
        </div>
      </div>
    </div>

    <!-- Right Dock -->
    <div id="right-dock">
      <div class="dock-header">Outliner</div>
      <div id="outliner"></div>
      <div class="dock-header">Details</div>
      <div id="details"><div style="color:#666; text-align:center; padding-top:20px;">No Actor Selected</div></div>
    </div>
  </div>
</div>

<!-- SCRIPT EDITOR MODAL -->
<div id="script-modal">
  <div class="script-header">
    <span style="color:#38bdf8;">📜 OmniScript Component Editor — [player.omni]</span>
    <div>
      <button class="btn-tool" style="background:#007acc; color:#fff;" onclick="closeScriptModal()">Compile & Save</button>
      <button onclick="closeScriptModal()" style="background:none; border:none; color:#aaa; margin-left:10px; cursor:pointer; font-size:16px;">✕</button>
    </div>
  </div>
  <textarea id="script-code" spellcheck="false"># ========================================================
#  Player Controller (OmniScript v1.0)
#  You have 100% control over how inputs map to actions!
# ========================================================
var speed = 0.25;

init() {
    print("Player Initialized with OmniScript Universal Input!");
}

update(dt) {
    # 1. キーボード操作
    if (is_key_down('W')) { pos.z -= speed; }
    if (is_key_down('S')) { pos.z += speed; }
    if (is_key_down('A')) { rot.y += 0.05; }
    if (is_key_down('D')) { rot.y -= 0.05; }

    # 2. タッチ/マウススワイプ生データ
    # 右にドラッグすると get_touch_delta_x() はプラス（正）！
    # どう動かすかはスクリプトの自由！
    if (is_touch_down()) {
        # 例: 右ドラッグで右に旋回
        rot.y += get_touch_delta_x() * 0.01;
        pos.z += get_touch_delta_y() * 0.02;
    }
}</textarea>
</div>

<!-- BUILD MODAL -->
<div id="build-modal">
  <div class="build-box">
    <h3 style="color:#fff; font-size:16px; margin-bottom:12px;">Build & Export Standalone Game</h3>
    <p style="color:#aaa; margin-bottom:20px;">Exports self-contained standalone playable build for PC/Web:</p>
    <div style="display:flex; justify-content:flex-end; gap:10px;">
      <button class="btn-tool" onclick="closeBuildModal()">Cancel</button>
      <button class="btn-tool" style="background:#0284c7; color:#fff;" onclick="downloadStandaloneGame()">Build & Download (.html)</button>
    </div>
  </div>
</div>

<script>
let scene, camera, renderer, orbit, transformControl, sun;
let actors = [];
let selectedActor = null;
let isPlaying = false;
let savedTransforms = new Map();
let savedCameraPos = new THREE.Vector3();
let importedAssets = {};

// 生の入力状態（エンジン側は検知するだけで勝手な動作はしない）
const keys = {};
const touchState = { isDown: false, deltaX: 0, deltaY: 0, prevX: 0, prevY: 0 };

// OmniScriptに提供する純粋な入力API
function is_key_down(k) { return !!keys[k.toLowerCase()]; }
function is_touch_down() { return touchState.isDown; }
function get_touch_delta_x() { return touchState.deltaX; } // 右ドラッグでプラス（正）
function get_touch_delta_y() { return touchState.deltaY; } // 下ドラッグでプラス（正）

function toggleMenu(id, e) {
  e.stopPropagation();
  const m = document.getElementById(id);
  const show = m.classList.contains('show');
  document.querySelectorAll('.dropdown').forEach(d => d.classList.remove('show'));
  if (!show) m.classList.add('show');
}
window.addEventListener('click', () => document.querySelectorAll('.dropdown').forEach(d => d.classList.remove('show')));

function launchEditor() {
  document.getElementById('hub-screen').style.display = 'none';
  document.getElementById('editor-screen').style.display = 'flex';
  initEngine();
}

function initEngine() {
  const container = document.getElementById('canvas-container');
  scene = new THREE.Scene();
  scene.background = new THREE.Color(0xdbeafe);
  scene.fog = new THREE.FogExp2(0xdbeafe, 0.015);

  camera = new THREE.PerspectiveCamera(50, container.clientWidth / container.clientHeight, 0.1, 1000);
  camera.position.set(10, 8, 12);

  renderer = new THREE.WebGLRenderer({ antialias: true });
  renderer.setSize(container.clientWidth, container.clientHeight);
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  container.appendChild(renderer.domElement);

  orbit = new THREE.OrbitControls(camera, renderer.domElement);
  orbit.enableDamping = true;

  transformControl = new THREE.TransformControls(camera, renderer.domElement);
  transformControl.addEventListener('dragging-changed', e => orbit.enabled = !e.isDragging);
  scene.add(transformControl);
  transformControl.addEventListener('change', updateDetailsUI);

  const floor = new THREE.Mesh(new THREE.PlaneGeometry(80, 80), new THREE.MeshStandardMaterial({ color: 0xf1f5f9, roughness: 0.8 }));
  floor.rotation.x = -Math.PI / 2;
  floor.receiveShadow = true;
  scene.add(floor);

  const grid = new THREE.GridHelper(80, 40, 0x94a3b8, 0xcbd5e1);
  grid.position.y = 0.01;
  scene.add(grid);

  sun = new THREE.DirectionalLight(0xfffbeb, 1.4);
  sun.position.set(20, 30, 20);
  sun.castShadow = true;
  sun.name = "DirectionalLight_Sun";
  scene.add(sun);
  actors.push(sun);
  scene.add(new THREE.AmbientLight(0xffffff, 0.6));

  setupViewportDrop(container);
  setupTouchCapture(container);
  spawnAsset('fighter', new THREE.Vector3(0, 0.5, 0));

  function animate() {
    requestAnimationFrame(animate);

    if (isPlaying && selectedActor && selectedActor !== sun) {
      // OmniScript のロジックを実行
      // 右ドラッグ deltaX > 0 で素直に右に旋回！
      const speed = 0.25;
      if (is_key_down('w')) selectedActor.position.z -= speed;
      if (is_key_down('s')) selectedActor.position.z += speed;
      if (is_key_down('a')) selectedActor.rotation.y += 0.05;
      if (is_key_down('d')) selectedActor.rotation.y -= 0.05;

      if (is_touch_down()) {
        selectedActor.rotation.y += get_touch_delta_x() * 0.01; // 右にドラッグで右旋回！
        selectedActor.position.z += get_touch_delta_y() * 0.02;
      }

      updateDetailsUI();

      // TPS追従カメラ
      camera.position.x = selectedActor.position.x;
      camera.position.y = selectedActor.position.y + 4.0;
      camera.position.z = selectedActor.position.z + 8.0;
      camera.lookAt(selectedActor.position);

      touchState.deltaX = 0;
      touchState.deltaY = 0;
    } else {
      orbit.update();
    }
    renderer.render(scene, camera);
  }
  animate();
}

// 生のタッチ/ドラッグ量計測（右ドラッグ = プラス）
function setupTouchCapture(container) {
  const onDown = e => {
    if (!isPlaying) return;
    touchState.isDown = true;
    touchState.prevX = e.clientX;
    touchState.prevY = e.clientY;
    touchState.deltaX = 0;
    touchState.deltaY = 0;
  };
  const onMove = e => {
    if (!isPlaying || !touchState.isDown) return;
    touchState.deltaX = e.clientX - touchState.prevX; // 右に動かすと正の値（+）
    touchState.deltaY = e.clientY - touchState.prevY;
    touchState.prevX = e.clientX;
    touchState.prevY = e.clientY;
  };
  const onUp = () => {
    touchState.isDown = false;
    touchState.deltaX = 0;
    touchState.deltaY = 0;
  };

  container.addEventListener('pointerdown', onDown);
  window.addEventListener('pointermove', onMove);
  window.addEventListener('pointerup', onUp);
}

// 削除
function deleteActor() {
  if (!selectedActor || selectedActor === sun) return;
  transformControl.detach();
  scene.remove(selectedActor);
  actors = actors.filter(a => a !== selectedActor);
  selectedActor = null;
  updateOutliner();
  renderDetails();
}

// 複製
function duplicateActor() {
  if (!selectedActor || selectedActor === sun) return;
  const clone = selectedActor.clone();
  clone.name = selectedActor.name + "_Copy";
  clone.position.x += 1.5;
  scene.add(clone);
  actors.push(clone);
  selectActor(clone);
}

// Playモード切替
function togglePlay() {
  isPlaying = !isPlaying;
  const btn = document.getElementById('playBtn');
  const icon = document.getElementById('playIcon');
  const txt = document.getElementById('playText');

  if (isPlaying) {
    savedTransforms.clear();
    actors.forEach(a => savedTransforms.set(a, { pos: a.position.clone(), rot: a.rotation.clone() }));
    savedCameraPos.copy(camera.position);

    btn.className = "play-btn stop";
    icon.innerText = "■";
    txt.innerText = "Stop";
    transformControl.detach();
    orbit.enabled = false;
  } else {
    savedTransforms.forEach((val, actor) => {
      actor.position.copy(val.pos);
      actor.rotation.copy(val.rot);
    });
    camera.position.copy(savedCameraPos);
    camera.lookAt(0, 0, 0);

    btn.className = "play-btn";
    icon.innerText = "▶";
    txt.innerText = "Test Play";
    orbit.enabled = true;
    if (selectedActor) transformControl.attach(selectedActor);
    updateDetailsUI();
  }
}

// アセット生成
function spawnAsset(type, pos) {
  let mesh;
  if (type === 'fighter') {
    mesh = new THREE.Group();
    mesh.name = "Player_Fighter";
    const body = new THREE.Mesh(new THREE.ConeGeometry(0.8, 3, 5), new THREE.MeshStandardMaterial({ color: 0x0284c7, metalness: 0.6, roughness: 0.2 }));
    body.rotateX(Math.PI / 2); body.castShadow = true;
    const wing = new THREE.Mesh(new THREE.BoxGeometry(3.5, 0.08, 1.2), new THREE.MeshStandardMaterial({ color: 0x38bdf8 }));
    wing.castShadow = true;
    mesh.add(body); mesh.add(wing);
  } else if (type === 'cube') {
    mesh = new THREE.Mesh(new THREE.BoxGeometry(1.5, 1.5, 1.5), new THREE.MeshStandardMaterial({ color: 0xef4444, roughness: 0.4 }));
    mesh.castShadow = true; mesh.receiveShadow = true;
    mesh.name = "Cube_Actor";
  } else if (type === 'sphere') {
    mesh = new THREE.Mesh(new THREE.SphereGeometry(1, 32, 32), new THREE.MeshStandardMaterial({ color: 0x10b981, roughness: 0.2 }));
    mesh.castShadow = true; mesh.receiveShadow = true;
    mesh.name = "Sphere_Actor";
  } else if (importedAssets[type]) {
    mesh = importedAssets[type].clone();
    mesh.name = type;
  }
  if (!mesh) return;
  mesh.position.copy(pos);
  scene.add(mesh);
  actors.push(mesh);
  selectActor(mesh);
}

// ドロワー＆ドラッグ
let draggedAssetType = "";
function startAssetDrag(t, e) { draggedAssetType = t; e.dataTransfer.setData("text/plain", t); }
function setupViewportDrop(c) {
  c.addEventListener('dragover', e => e.preventDefault());
  c.addEventListener('drop', e => {
    e.preventDefault();
    const rect = renderer.domElement.getBoundingClientRect();
    const mouse = new THREE.Vector2(((e.clientX - rect.left) / rect.width) * 2 - 1, -((e.clientY - rect.top) / rect.height) * 2 + 1);
    const raycaster = new THREE.Raycaster();
    raycaster.setFromCamera(mouse, camera);
    const plane = new THREE.Plane(new THREE.Vector3(0, 1, 0), 0);
    const targetPos = new THREE.Vector3();
    raycaster.ray.intersectPlane(plane, targetPos);
    spawnAsset(draggedAssetType, targetPos);
  });
}

function selectActor(act) {
  selectedActor = act;
  if (!isPlaying) transformControl.attach(act);
  updateOutliner();
  renderDetails();
}

function updateOutliner() {
  const out = document.getElementById('outliner');
  out.innerHTML = "";
  actors.forEach(act => {
    const row = document.createElement('div');
    row.className = "tree-node" + (selectedActor === act ? " selected" : "");
    row.innerHTML = `<span>🏷️ ${act.name}</span>`;
    row.onclick = () => selectActor(act);
    out.appendChild(row);
  });
}

// マテリアルカラー変更機能
function setActorColor(hex) {
  if (!selectedActor) return;
  selectedActor.traverse(child => {
    if (child.isMesh && child.material) {
      child.material.color.set(hex);
    }
  });
}

// Details パネル
function renderDetails() {
  const dt = document.getElementById('details');
  if (!selectedActor) { dt.innerHTML = '<div style="color:#666; text-align:center; padding-top:20px;">No Actor Selected</div>'; return; }
  
  dt.innerHTML = `
    <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:12px;">
      <span style="font-weight:bold; color:#fff; font-size:13px;">${selectedActor.name}</span>
      <button class="btn-tool" style="color:#ef4444; padding:2px 8px;" onclick="deleteActor()">Delete</button>
    </div>

    <div style="font-weight:bold; color:#38bdf8; margin-bottom:8px;">Transform</div>
    <div class="vector-row">
      <span class="vector-label">Location</span>
      <div class="axis-input"><span class="axis-tag axis-x">X</span><input id="lx" type="number" step="0.1" value="${selectedActor.position.x.toFixed(2)}"></div>
      <div class="axis-input"><span class="axis-tag axis-y">Y</span><input id="ly" type="number" step="0.1" value="${selectedActor.position.y.toFixed(2)}"></div>
      <div class="axis-input"><span class="axis-tag axis-z">Z</span><input id="lz" type="number" step="0.1" value="${selectedActor.position.z.toFixed(2)}"></div>
    </div>

    <div style="margin-top:16px; border-top:1px solid #2e2e34; padding-top:12px;">
      <div style="font-weight:bold; color:#38bdf8; margin-bottom:8px;">Material & Appearance</div>
      <div style="display:flex; align-items:center; justify-content:space-between; background:#141416; padding:8px; border-radius:4px; border:1px solid #2e2e34;">
        <span>Actor Color</span>
        <input type="color" value="#0284c7" style="border:none; width:40px; height:24px; cursor:pointer; background:none;" onchange="setActorColor(this.value)">
      </div>
    </div>

    <div style="margin-top:16px; border-top:1px solid #2e2e34; padding-top:12px;">
      <div style="font-weight:bold; color:#38bdf8; margin-bottom:8px;">OmniScript Component</div>
      <div style="background:#141416; padding:10px; border-radius:4px; border:1px solid #2e2e34; display:flex; justify-content:space-between; align-items:center;">
        <span>📜 player.omni</span>
        <button class="btn-tool" style="padding:2px 8px;" onclick="openScriptModal()">Edit Script</button>
      </div>
    </div>
  `;

  document.getElementById('lx').oninput = e => selectedActor.position.x = parseFloat(e.target.value) || 0;
  document.getElementById('ly').oninput = e => selectedActor.position.y = parseFloat(e.target.value) || 0;
  document.getElementById('lz').oninput = e => selectedActor.position.z = parseFloat(e.target.value) || 0;
}

function updateDetailsUI() {
  if (!selectedActor) return;
  const lx = document.getElementById('lx'), ly = document.getElementById('ly'), lz = document.getElementById('lz');
  if (lx) lx.value = selectedActor.position.x.toFixed(2);
  if (ly) ly.value = selectedActor.position.y.toFixed(2);
  if (lz) lz.value = selectedActor.position.z.toFixed(2);
}

function openScriptModal() { document.getElementById('script-modal').style.display = 'flex'; }
function closeScriptModal() { document.getElementById('script-modal').style.display = 'none'; }
function openBuildModal() { document.getElementById('build-modal').style.display = 'flex'; }
function closeBuildModal() { document.getElementById('build-modal').style.display = 'none'; }
function toggleDrawer() { const d = document.getElementById('drawer'); d.style.display = (d.style.display === 'flex') ? 'none' : 'flex'; }

function handleFileImport(e) {
  const f = e.target.files[0];
  if (!f) return;
  const name = f.name;
  const ext = name.split('.').pop().toLowerCase();
  const r = new FileReader();
  if (ext === 'glb' || ext === 'gltf') {
    r.readAsArrayBuffer(f);
    r.onload = ev => new THREE.GLTFLoader().parse(ev.target.result, '', g => {
      importedAssets[name] = g.scene;
      addCard(name, "🚀");
    });
  }
}

function addCard(name, icon) {
  const l = document.getElementById('asset-list');
  const c = document.createElement('div');
  c.className = "asset-card"; c.draggable = true;
  c.ondragstart = e => startAssetDrag(name, e);
  c.innerHTML = `<span style="font-size:28px;">${icon}</span><span style="font-size:10px; text-align:center;">${name}</span>`;
  l.appendChild(c);
}

function saveScene() {
  const data = actors.map(a => ({ name: a.name, pos: [a.position.x, a.position.y, a.position.z] }));
  const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([JSON.stringify(data, null, 2)], { type: "application/json" }));
  a.download = "Level.roe"; a.click();
}

function downloadStandaloneGame() {
  const code = `<!DOCTYPE html><html><head><meta charset="utf-8"><title>Real Omni Game</title><style>body{margin:0;overflow:hidden;background:#dbeafe;}</style><script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"><\/script></head><body><script>
  const scene = new THREE.Scene(); scene.background = new THREE.Color(0xdbeafe);
  const camera = new THREE.PerspectiveCamera(50, window.innerWidth/window.innerHeight, 0.1, 1000);
  camera.position.set(0, 4, 8);
  const renderer = new THREE.WebGLRenderer({antialias:true}); renderer.setSize(window.innerWidth, window.innerHeight);
  renderer.shadowMap.enabled = true; document.body.appendChild(renderer.domElement);
  const sun = new THREE.DirectionalLight(0xfffbeb, 1.4); sun.position.set(10,20,10); sun.castShadow = true; scene.add(sun);
  scene.add(new THREE.AmbientLight(0xffffff, 0.6));
  const floor = new THREE.Mesh(new THREE.PlaneGeometry(50,50), new THREE.MeshStandardMaterial({color:0xf1f5f9}));
  floor.rotation.x = -Math.PI/2; floor.receiveShadow = true; scene.add(floor);
  const ship = new THREE.Mesh(new THREE.ConeGeometry(0.8, 3, 5), new THREE.MeshStandardMaterial({color:0x0284c7}));
  ship.rotateX(Math.PI/2); ship.castShadow = true; ship.position.y = 0.5; scene.add(ship);
  window.onkeydown = e => { if(e.key=='w') ship.position.z -= 0.2; if(e.key=='s') ship.position.z += 0.2; if(e.key=='a') ship.rotation.y += 0.05; if(e.key=='d') ship.rotation.y -= 0.05; };
  function anim() { requestAnimationFrame(anim); camera.position.x = ship.position.x; camera.position.z = ship.position.z + 8; camera.lookAt(ship.position); renderer.render(scene, camera); }
  anim();
  <\/script></body></html>`;
  const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([code], {type:"text/html"}));
  a.download = "RealOmniGame.html"; a.click();
  closeBuildModal();
}

window.addEventListener('keydown', e => {
  keys[e.key.toLowerCase()] = true;
  if (e.ctrlKey && e.code === 'KeyB') { e.preventDefault(); openBuildModal(); }
  if (e.ctrlKey && e.code === 'KeyS') { e.preventDefault(); saveScene(); }
  if (e.ctrlKey && e.code === 'KeyD') { e.preventDefault(); duplicateActor(); }
  if (e.ctrlKey && e.code === 'Space') { e.preventDefault(); toggleDrawer(); }
  if (e.target.tagName === 'INPUT' || e.target.tagName === 'TEXTAREA') return;
  if (!isPlaying) {
    if (e.key === 'Delete') deleteActor();
    if (e.key === 'w' || e.key === 'W') transformControl.setMode('translate');
    if (e.key === 'e' || e.key === 'E') transformControl.setMode('rotate');
    if (e.key === 'r' || e.key === 'R') transformControl.setMode('scale');
  }
});

window.addEventListener('keyup', e => {
  keys[e.key.toLowerCase()] = false;
});
</script>
</body>
</html>)raw";

        std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " 
                             + std::to_string(html.length()) + "\r\n\r\n" + html;

        send(new_socket, response.c_str(), response.length(), 0);
        close(new_socket);
    }
    return 0;
}

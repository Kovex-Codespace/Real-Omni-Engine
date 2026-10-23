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
    std::cout << "  Real Omni Engine [v0.02-alpha] Menu System Online      " << std::endl;
    std::cout << "========================================================" << std::endl;

    while (true) {
        int new_socket = accept(server_fd, NULL, NULL);
        if (new_socket < 0) continue;

        std::string html = R"raw(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<title>Real Omni Engine (v0.02-alpha)</title>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; user-select: none; }
  body { background: #111; color: #ccc; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; height: 100vh; overflow: hidden; font-size: 11px; }

  /* ================= HUB / LAUNCHER ================= */
  #hub-screen { position: fixed; inset: 0; background: #141416; z-index: 1000; display: flex; flex-direction: column; }
  .hub-top { height: 40px; background: #1a1a1e; border-bottom: 1px solid #28282e; display: flex; align-items: center; padding: 0 20px; font-weight: bold; color: #fff; font-size: 13px; gap: 8px; }
  .hub-body { flex: 1; display: flex; }
  .hub-sidebar { width: 220px; background: #161619; border-right: 1px solid #28282e; padding: 16px 0; }
  .hub-nav { padding: 10px 20px; color: #aaa; cursor: pointer; font-weight: 500; }
  .hub-nav.active { background: #222228; color: #fff; border-left: 3px solid #007acc; }
  .hub-content { flex: 1; padding: 30px; display: flex; flex-direction: column; gap: 20px; }
  .template-card { width: 200px; height: 160px; background: #1c1c21; border: 1px solid #2c2c34; border-radius: 6px; padding: 16px; cursor: pointer; display: flex; flex-direction: column; justify-content: space-between; }
  .template-card:hover { border-color: #007acc; background: #22222a; }

  /* ================= EDITOR & FUNCTIONAL MENU ================= */
  #editor-screen { display: none; height: 100vh; flex-direction: column; }
  
  /* Menu Bar */
  #menu-bar { height: 28px; background: #161616; border-bottom: 1px solid #222; display: flex; align-items: center; padding: 0 6px; position: relative; z-index: 50; }
  .menu-item { padding: 4px 10px; cursor: pointer; color: #aaa; border-radius: 3px; position: relative; font-weight: 500; }
  .menu-item:hover, .menu-item.active { background: #222; color: #fff; }
  
  /* Dropdown Menus */
  .dropdown { position: absolute; top: 28px; left: 0; background: #1e1e1e; border: 1px solid #333; border-radius: 4px; box-shadow: 0 8px 24px rgba(0,0,0,0.6); min-width: 180px; display: none; flex-direction: column; padding: 4px 0; z-index: 100; }
  .dropdown.show { display: flex; }
  .menu-row { padding: 6px 14px; display: flex; justify-content: space-between; align-items: center; cursor: pointer; color: #ccc; }
  .menu-row:hover { background: #007acc; color: #fff; }
  .menu-divider { height: 1px; background: #2a2a2a; margin: 4px 0; }
  .menu-shortcut { color: #777; font-size: 10px; }
  .menu-row:hover .menu-shortcut { color: #ddd; }

  /* Toolbar */
  #toolbar { height: 44px; background: #1b1b1b; border-bottom: 1px solid #262626; display: flex; align-items: center; justify-content: space-between; padding: 0 14px; }
  .play-btn { background: #007acc; color: #fff; border: none; border-radius: 4px; padding: 6px 20px; font-weight: bold; cursor: pointer; }
  
  /* Workspace */
  #workspace { flex: 1; display: flex; position: relative; overflow: hidden; }
  #viewport-area { flex: 1; position: relative; background: #0a0a0c; }
  canvas { width: 100%; height: 100%; display: block; }
  
  /* Right Dock */
  #right-dock { width: 320px; background: #181818; border-left: 1px solid #262626; display: flex; flex-direction: column; }
  .dock-header { background: #202020; border-bottom: 1px solid #2a2a2a; padding: 7px 12px; font-weight: bold; color: #aaa; text-transform: uppercase; font-size: 10px; }
  #outliner { height: 45%; border-bottom: 1px solid #262626; overflow-y: auto; }
  .tree-node { padding: 6px 14px; cursor: pointer; display: flex; justify-content: space-between; color: #ccc; }
  .tree-node:hover { background: #222; }
  .tree-node.selected { background: #094771; color: #fff; }
  
  #details { flex: 1; overflow-y: auto; padding: 12px; }
  .vector-row { display: flex; align-items: center; gap: 6px; margin-bottom: 6px; }
  .vector-label { width: 50px; color: #888; }
  .axis-input { display: flex; align-items: center; flex: 1; background: #111; border: 1px solid #2a2a2a; border-radius: 3px; }
  .axis-tag { padding: 3px 6px; font-weight: bold; font-size: 9px; color: #fff; }
  .axis-x { background: #e11d48; } .axis-y { background: #22c55e; } .axis-z { background: #3b82f6; }
  .axis-input input { flex: 1; background: transparent; border: none; color: #ddd; padding: 3px; font-family: monospace; font-size: 11px; text-align: right; outline: none; width: 40px; }

  /* Content Drawer */
  #drawer-btn { position: absolute; bottom: 0; left: 0; background: #202020; border-top: 1px solid #333; border-right: 1px solid #333; padding: 6px 14px; font-weight: bold; color: #ccc; cursor: pointer; z-index: 20; }
  #drawer { position: absolute; bottom: 0; left: 0; width: 100%; height: 240px; background: #161616; border-top: 2px solid #007acc; display: none; flex-direction: column; z-index: 30; }
  .drawer-bar { height: 36px; background: #1f1f1f; display: flex; align-items: center; justify-content: space-between; padding: 0 12px; border-bottom: 1px solid #2a2a2a; }
  .asset-grid { flex: 1; padding: 14px; display: flex; gap: 14px; overflow-x: auto; align-items: center; }
  .asset-card { width: 85px; height: 95px; background: #202020; border: 1px solid #2c2c2c; border-radius: 4px; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 6px; cursor: pointer; }
  .btn-import { background: #2b2b30; color: #38bdf8; border: 1px solid #38bdf8; border-radius: 4px; padding: 4px 10px; cursor: pointer; font-weight: bold; }
  .btn-import:hover { background: #38bdf8; color: #000; }

  /* Modal Dialog (Help / About) */
  #about-modal { position: fixed; inset: 0; background: rgba(0,0,0,0.7); display: none; align-items: center; justify-content: center; z-index: 2000; }
  .modal-box { background: #18181b; border: 1px solid #333; border-radius: 6px; width: 420px; padding: 24px; box-shadow: 0 20px 40px rgba(0,0,0,0.8); }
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
  <div class="hub-top">
    <span>⚡ Real Omni Engine</span>
    <span style="font-size:10px; color:#666; font-weight:normal;">v0.02-alpha</span>
  </div>
  <div class="hub-body">
    <div class="hub-sidebar">
      <div class="hub-nav active">Projects</div>
    </div>
    <div class="hub-content">
      <h2 style="color:#fff; font-size:18px;">Select Project Template</h2>
      <div class="template-card" onclick="launchEditor()">
        <div>
          <div style="font-weight:bold; color:#fff; font-size:13px;">Blank 3D Level</div>
          <div style="color:#777; margin-top:6px;">Clean empty scene with sun and infinite grid.</div>
        </div>
        <div style="color:#007acc; font-weight:bold;">Open Project →</div>
      </div>
    </div>
  </div>
</div>

<!-- EDITOR -->
<div id="editor-screen">
  <!-- FUNCTIONAL MENU BAR -->
  <div id="menu-bar">
    <!-- File -->
    <div class="menu-item" onclick="toggleMenu('menu-file', event)">File
      <div class="dropdown" id="menu-file">
        <div class="menu-row" onclick="newScene()"><span>New Level</span><span class="menu-shortcut">Ctrl+N</span></div>
        <div class="menu-row" onclick="saveScene()"><span>Save Scene</span><span class="menu-shortcut">Ctrl+S</span></div>
        <div class="menu-divider"></div>
        <div class="menu-row" onclick="document.getElementById('file-importer').click()"><span>Import Asset...</span></div>
      </div>
    </div>

    <!-- Edit -->
    <div class="menu-item" onclick="toggleMenu('menu-edit', event)">Edit
      <div class="dropdown" id="menu-edit">
        <div class="menu-row" onclick="duplicateActor()"><span>Duplicate</span><span class="menu-shortcut">Ctrl+D</span></div>
        <div class="menu-row" onclick="deleteActor()"><span>Delete</span><span class="menu-shortcut">Delete</span></div>
      </div>
    </div>

    <!-- Window -->
    <div class="menu-item" onclick="toggleMenu('menu-window', event)">Window
      <div class="dropdown" id="menu-window">
        <div class="menu-row" onclick="toggleDock('outliner')"><span>Toggle Outliner</span></div>
        <div class="menu-row" onclick="toggleDock('details')"><span>Toggle Details</span></div>
        <div class="menu-row" onclick="toggleDrawer()"><span>Toggle Content Drawer</span><span class="menu-shortcut">Ctrl+Space</span></div>
      </div>
    </div>

    <!-- Help -->
    <div class="menu-item" onclick="toggleMenu('menu-help', event)">Help
      <div class="dropdown" id="menu-help">
        <div class="menu-row" onclick="openAbout()"><span>About Real Omni Engine</span></div>
      </div>
    </div>
  </div>

  <!-- Toolbar -->
  <div id="toolbar">
    <span style="color:#007acc; font-weight:bold;">▲ Selection Mode</span>
    <button class="play-btn" id="playBtn" onclick="togglePlay()">▶ Play</button>
    <div style="font-size:11px; color:#555;">Real Omni Engine [v0.02-alpha]</div>
  </div>

  <!-- Workspace -->
  <div id="workspace">
    <div id="viewport-area">
      <div id="canvas-container" style="width:100%; height:100%;"></div>

      <div id="drawer-btn" onclick="toggleDrawer()">
        📁 Content Drawer (Ctrl+Space)
      </div>

      <!-- Content Drawer -->
      <div id="drawer">
        <div class="drawer-bar">
          <div style="display:flex; align-items:center; gap:12px;">
            <span>Content / Assets</span>
            <button class="btn-import" onclick="document.getElementById('file-importer').click()">+ Import from PC</button>
            <input type="file" id="file-importer" accept=".glb,.gltf,.obj" style="display:none;" onchange="handleFileImport(event)">
          </div>
          <button onclick="toggleDrawer()" style="background:none; border:none; color:#aaa; cursor:pointer;">✕</button>
        </div>
        <div class="asset-grid" id="asset-list">
          <div style="color:#666; padding-left:10px;">No external assets. Click [+ Import from PC] to load .glb or .obj.</div>
        </div>
      </div>
    </div>

    <!-- Right Dock -->
    <div id="right-dock">
      <div class="dock-header" id="outliner-head">Outliner</div>
      <div id="outliner"></div>

      <div class="dock-header" id="details-head">Details</div>
      <div id="details">
        <div style="color:#666; text-align:center; padding-top:20px;">No Actor Selected</div>
      </div>
    </div>
  </div>
</div>

<!-- ABOUT MODAL -->
<div id="about-modal" onclick="closeAbout(event)">
  <div class="modal-box" onclick="event.stopPropagation()">
    <h3 style="color:#fff; font-size:15px; margin-bottom:8px;">Real Omni Engine</h3>
    <div style="color:#007acc; font-weight:bold; margin-bottom:12px;">Version: 0.02-alpha (Prototype Stage)</div>
    <p style="color:#aaa; line-height:1.6; margin-bottom:16px;">
      Architecture: C++20 Core + C-API + Native OmniScript.<br>
      Renderer: WebGL Unified PBR Pipeline.
    </p>
    <div style="background:#111; padding:10px; border-radius:4px; font-family:monospace; font-size:10px; color:#ddd; margin-bottom:16px;">
      <b>Shortcuts:</b><br>
      • W / E / R : Translate / Rotate / Scale<br>
      • Ctrl + Space : Content Drawer<br>
      • Ctrl + S : Save Scene (.roe)<br>
      • Ctrl + D : Duplicate Selected Actor<br>
      • Delete : Remove Selected Actor
    </div>
    <button class="play-btn" style="width:100%;" onclick="closeAbout()">Close</button>
  </div>
</div>

<script>
let scene, camera, renderer, orbit, transformControl;
let actors = [];
let selectedActor = null;
let isPlaying = false;

// 1. メニューバーのドロップダウン制御
function toggleMenu(menuId, event) {
  event.stopPropagation();
  const menu = document.getElementById(menuId);
  const isShown = menu.classList.contains('show');
  closeAllMenus();
  if (!isShown) menu.classList.add('show');
}

function closeAllMenus() {
  document.querySelectorAll('.dropdown').forEach(d => d.classList.remove('show'));
}
window.addEventListener('click', closeAllMenus);

// メニュー機能の実装
function newScene() {
  if (confirm("Create new blank level? Unsaved changes will be lost.")) {
    actors.forEach(a => { if (a !== sun) scene.remove(a); });
    actors = [sun];
    transformControl.detach();
    selectedActor = null;
    updateOutliner();
    renderDetails();
  }
}

function saveScene() {
  const data = actors.map(a => ({
    name: a.name,
    pos: [a.position.x, a.position.y, a.position.z],
    rot: [a.rotation.x, a.rotation.y, a.rotation.z]
  }));
  const blob = new Blob([JSON.stringify(data, null, 2)], { type: "application/json" });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = "Level_Default.roe";
  a.click();
}

function duplicateActor() {
  if (!selectedActor || selectedActor === sun) return;
  const clone = selectedActor.clone();
  clone.name = selectedActor.name + "_Copy";
  clone.position.x += 1.0;
  scene.add(clone);
  actors.push(clone);
  selectActor(clone);
}

function deleteActor() {
  if (!selectedActor || selectedActor === sun) return;
  transformControl.detach();
  scene.remove(selectedActor);
  actors = actors.filter(a => a !== selectedActor);
  selectedActor = null;
  updateOutliner();
  renderDetails();
}

function toggleDock(id) {
  const el = document.getElementById(id);
  const head = document.getElementById(id + "-head");
  const isHidden = el.style.display === "none";
  el.style.display = isHidden ? "block" : "none";
  head.style.display = isHidden ? "block" : "none";
}

function openAbout() { document.getElementById('about-modal').style.display = 'flex'; }
function closeAbout() { document.getElementById('about-modal').style.display = 'none'; }

// 2. エンジン起動
function launchEditor() {
  document.getElementById('hub-screen').style.display = 'none';
  document.getElementById('editor-screen').style.display = 'flex';
  initEngine();
}

let sun;
function initEngine() {
  const container = document.getElementById('canvas-container');
  scene = new THREE.Scene();
  scene.background = new THREE.Color(0x0e0e0e);

  camera = new THREE.PerspectiveCamera(50, container.clientWidth / container.clientHeight, 0.1, 1000);
  camera.position.set(8, 6, 10);

  renderer = new THREE.WebGLRenderer({ antialias: true });
  renderer.setSize(container.clientWidth, container.clientHeight);
  renderer.shadowMap.enabled = true;
  container.appendChild(renderer.domElement);

  orbit = new THREE.OrbitControls(camera, renderer.domElement);
  orbit.enableDamping = true;

  transformControl = new THREE.TransformControls(camera, renderer.domElement);
  transformControl.addEventListener('dragging-changed', e => orbit.enabled = !e.isDragging);
  scene.add(transformControl);
  transformControl.addEventListener('change', updateDetailsUI);

  // 床グリッド & 太陽光
  scene.add(new THREE.GridHelper(30, 30, 0x333333, 0x1c1c1c));

  sun = new THREE.DirectionalLight(0xffffff, 1.2);
  sun.position.set(10, 20, 15);
  sun.name = "DirectionalLight_Sun";
  scene.add(sun);
  actors.push(sun);

  scene.add(new THREE.AmbientLight(0xffffff, 0.3));
  updateOutliner();

  function animate() {
    requestAnimationFrame(animate);
    orbit.update();
    renderer.render(scene, camera);
  }
  animate();
}

// 3. インポーター
function handleFileImport(event) {
  const file = event.target.files[0];
  if (!file) return;

  const fileName = file.name;
  const ext = fileName.split('.').pop().toLowerCase();
  const reader = new FileReader();

  if (ext === 'glb' || ext === 'gltf') {
    reader.readAsArrayBuffer(file);
    reader.onload = function(e) {
      new THREE.GLTFLoader().parse(e.target.result, '', function(gltf) {
        const obj = gltf.scene;
        obj.name = fileName;
        obj.position.set(0, 0, 0);
        scene.add(obj);
        actors.push(obj);
        registerAssetCard(fileName, "🚀");
        selectActor(obj);
      });
    };
  } else if (ext === 'obj') {
    reader.readAsText(file);
    reader.onload = function(e) {
      const obj = new THREE.OBJLoader().parse(e.target.result);
      obj.name = fileName;
      obj.position.set(0, 0, 0);
      scene.add(obj);
      actors.push(obj);
      registerAssetCard(fileName, "📦");
      selectActor(obj);
    };
  }
}

function registerAssetCard(name, icon) {
  const list = document.getElementById('asset-list');
  if (list.innerHTML.includes("No external assets")) list.innerHTML = "";
  const card = document.createElement('div');
  card.className = "asset-card";
  card.innerHTML = `<span style="font-size:24px;">${icon}</span><span style="font-size:10px; text-align:center; word-break:break-all;">${name}</span>`;
  list.appendChild(card);
}

// 4. Outliner & Details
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

function selectActor(act) {
  selectedActor = act;
  transformControl.attach(act);
  updateOutliner();
  renderDetails();
}

function renderDetails() {
  const dt = document.getElementById('details');
  if (!selectedActor) { dt.innerHTML = '<div style="color:#666; text-align:center; padding-top:20px;">No Actor Selected</div>'; return; }

  dt.innerHTML = `
    <div style="font-weight:bold; color:#fff; margin-bottom:12px;">${selectedActor.name}</div>
    <div style="font-weight:bold; color:#9cdcfe; margin-bottom:8px;">Transform</div>
    <div class="vector-row">
      <span class="vector-label">Location</span>
      <div class="axis-input"><span class="axis-tag axis-x">X</span><input id="lx" type="number" step="0.1" value="${selectedActor.position.x.toFixed(2)}"></div>
      <div class="axis-input"><span class="axis-tag axis-y">Y</span><input id="ly" type="number" step="0.1" value="${selectedActor.position.y.toFixed(2)}"></div>
      <div class="axis-input"><span class="axis-tag axis-z">Z</span><input id="lz" type="number" step="0.1" value="${selectedActor.position.z.toFixed(2)}"></div>
    </div>
  `;
  document.getElementById('lx').oninput = e => selectedActor.position.x = parseFloat(e.target.value) || 0;
  document.getElementById('ly').oninput = e => selectedActor.position.y = parseFloat(e.target.value) || 0;
  document.getElementById('lz').oninput = e => selectedActor.position.z = parseFloat(e.target.value) || 0;
}

function updateDetailsUI() {
  if (!selectedActor) return;
  const lx = document.getElementById('lx');
  const ly = document.getElementById('ly');
  const lz = document.getElementById('lz');
  if (lx) lx.value = selectedActor.position.x.toFixed(2);
  if (ly) ly.value = selectedActor.position.y.toFixed(2);
  if (lz) lz.value = selectedActor.position.z.toFixed(2);
}

function toggleDrawer() {
  const d = document.getElementById('drawer');
  d.style.display = (d.style.display === 'flex') ? 'none' : 'flex';
}

// ショートカットキー対応
window.addEventListener('keydown', e => {
  if (e.ctrlKey && e.code === 'KeyS') { e.preventDefault(); saveScene(); }
  if (e.ctrlKey && e.code === 'KeyD') { e.preventDefault(); duplicateActor(); }
  if (e.ctrlKey && e.code === 'Space') { e.preventDefault(); toggleDrawer(); }
  if (e.target.tagName === 'INPUT') return;
  if (e.key === 'Delete') deleteActor();
  if (e.key === 'w' || e.key === 'W') transformControl.setMode('translate');
  if (e.key === 'e' || e.key === 'E') transformControl.setMode('rotate');
  if (e.key === 'r' || e.key === 'R') transformControl.setMode('scale');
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

import * as THREE from 'three';
import {OrbitControls} from 'three/addons/controls/OrbitControls.js';
import {TransformControls} from 'three/addons/controls/TransformControls.js';
import {GLTFLoader} from 'three/addons/loaders/GLTFLoader.js';
import {FBXLoader} from 'three/addons/loaders/FBXLoader.js';
import {resolveSelectionRoot,shouldHandleViewportClick,collectSubtreeIds,canReparent,createCoalescedPusher} from './selection-sync.js';
import {normalizeMaterial,materialForDocument,rgbaToHex,hexToRgba,materialWithColor,materialWithTexture,materialWithRoughness,DEFAULT_MATERIAL_ROUGHNESS} from './material-sync.js';
import {classifyAsset,groupAssets,assetDragPayload,findDraggedAsset,mergeAssetListing} from './asset-sync.js';
import {shouldBlockSaveAfterLoadError,preservedModelAsset} from './save-guard.js';
import {collectSceneExtras,mergeSceneExtras} from './scene-fields.js';
import {normalizePhysics,physicsForDocument,defaultPhysics,inputMask,createPlaySimulation} from './physics-sync.js';
import {normalizeSprite,spriteToDocument,spriteFromDocument,defaultSprite,spriteReferenceError,spritePhysicsDefaults,normalizeText,textToDocument,textFromDocument,defaultText,textContentError,textWorldWidth} from './sprite-sync.js';
const $=id=>document.getElementById(id), view=$('view'), scene=new THREE.Scene();
scene.background=new THREE.Color(0x202832);
const camera=new THREE.PerspectiveCamera(50,1,.05,2000);camera.position.set(8,6,10);
const renderer=new THREE.WebGLRenderer({antialias:true});renderer.setPixelRatio(Math.min(devicePixelRatio,2));renderer.shadowMap.enabled=true;renderer.outputColorSpace=THREE.SRGBColorSpace;renderer.toneMapping=THREE.ACESFilmicToneMapping;renderer.toneMappingExposure=1.15;view.prepend(renderer.domElement);
scene.add(new THREE.HemisphereLight(0xc9ddff,0x38313a,2));const sun=new THREE.DirectionalLight(0xffffff,2.2);sun.position.set(5,9,4);sun.castShadow=true;scene.add(sun);
const grid=new THREE.GridHelper(40,40,0x788ba4,0x485769);scene.add(grid);const axes=new THREE.AxesHelper(1.5);scene.add(axes);
const orbit=new OrbitControls(camera,renderer.domElement);orbit.enableDamping=true;orbit.target.set(0,.7,0);
const gizmo=new TransformControls(camera,renderer.domElement);scene.add(gizmo);
let selected=null,tool='select',playing=false,paused=false,snapshot=null,playSim=null,playNative=false,playStepBusy=false,lastPlayTime=0;const playKeys=new Set();let listMode=false,serial=0,saveBlockedReason=null,sceneExtras=null;const objects=[],assets=[];
// Native scene session (Tauri): the editor keeps one native C++ scene alive
// for the session, so hierarchy/inspector edits sync to the same native
// scene that save/load validate. Hierarchy is the data model + native
// truth in this slice: the Three.js viewport hierarchy mirrors it, so
// object transforms are parent-local everywhere (document version 3,
// native scene, viewport). Legacy version 1/2 documents stored
// world-space transforms and are converted on load. In the browser
// preview (no Tauri) these helpers are no-ops and the scene document stays
// the source of truth; save/load re-sync the native scene.
function tauriInvoke(){return window.__TAURI_INTERNALS__?.invoke?.bind(window.__TAURI_INTERNALS__)||null}
function projectPath(){return projectQuery.get('path')||''}
// Imported-model files travel over the Tauri invoke bridge as base64 (the
// shell has no binary channel). In the browser preview there is no Tauri,
// so assets stay in memory only and are not persisted.
function fileToBase64(file){return file.arrayBuffer().then(buffer=>{const bytes=new Uint8Array(buffer);let binary='';for(let i=0;i<bytes.length;i+=0x8000)binary+=String.fromCharCode.apply(null,bytes.subarray(i,i+0x8000));return btoa(binary)})}
function base64ToBlob(b64,type){const binary=atob(b64),bytes=new Uint8Array(binary.length);for(let i=0;i<binary.length;i++)bytes[i]=binary.charCodeAt(i);return new Blob([bytes],{type})}
// Reload one imported model from the project Assets/ folder via the Tauri
// shell. Returns the loaded THREE object, or rejects when the file cannot
// be resolved (caller keeps the empty placeholder + warning in that case).
async function loadModelFromSource(source,ext){
 const invoke=tauriInvoke();if(!invoke||!projectPath()||!source)return Promise.reject(new Error('No Tauri asset source'));
 const b64=await invoke('read_asset_file',{projectPath:projectPath(),relativePath:source});
 const blob=base64ToBlob(b64,ext==='fbx'?'application/octet-stream':'model/gltf-binary');
 const url=URL.createObjectURL(blob),loader=ext==='fbx'?new FBXLoader():new GLTFLoader();
 return new Promise((resolve,reject)=>loader.load(url,result=>{URL.revokeObjectURL(url);resolve(ext==='fbx'?result:result.scene)},undefined,error=>{URL.revokeObjectURL(url);reject(error)}));
}
function nativeRotation(o){return [THREE.MathUtils.radToDeg(o.rotation.x),THREE.MathUtils.radToDeg(o.rotation.y),THREE.MathUtils.radToDeg(o.rotation.z)]}
function syncEntityToNative(o){
 const invoke=tauriInvoke();if(!invoke||!projectPath())return;
 const finish=id=>{o.userData.nativeId=id;if(selected===o)renderInspector();return invoke('native_set_transform',{editorId:o.userData.id,position:o.position.toArray(),rotation:nativeRotation(o),scale:o.scale.toArray()})};
 const plain=()=>invoke('native_create_entity',{editorId:o.userData.id,name:o.name,parentEditorId:o.userData.parentId??null}).then(finish);
 // Imported models instantiate their real node/mesh hierarchy in the
 // native scene when the Assimp bridge is linked; without it the shell
 // reports why and the plain native entity remains the fallback.
 const source=o.userData.asset?.sourcePath;
 if(source){
  invoke('native_import_model',{editorId:o.userData.id,name:o.name,projectPath:projectPath(),source,parentEditorId:o.userData.parentId??null})
   .then(info=>{log('Native model hierarchy synchronized: '+info.entityCount+' entities.','ok');return finish(info.nativeId)})
   .catch(error=>{log('Native model import unavailable, using plain entity: '+String(error),'warn');return plain()})
   .catch(error=>log('Native entity sync failed: '+String(error),'error'));
  return;
 }
 plain().catch(error=>log('Native entity sync failed: '+String(error),'error'));
}
function pushTransform(o){
 const invoke=tauriInvoke();if(!invoke||!projectPath()||o.userData.nativeId==null)return;
 invoke('native_set_transform',{editorId:o.userData.id,position:o.position.toArray(),rotation:nativeRotation(o),scale:o.scale.toArray()}).catch(error=>log('Native transform sync failed: '+String(error),'error'));
}
async function syncParentToNative(o){
 const invoke=tauriInvoke();if(!invoke||!projectPath())return true;
 try{const ok=await invoke('native_set_parent',{editorId:o.userData.id,parentEditorId:o.userData.parentId??null});return ok!==false}
 catch(error){log('Native parent sync failed: '+String(error),'error');return false}
}
async function refreshNativeIds(){
 const invoke=tauriInvoke();if(!invoke||!projectPath())return;
 try{
  const infos=await invoke('native_list_entities',{});
  const byId=new Map(objects.map(o=>[o.userData.id,o]));
  infos.forEach(info=>{const o=byId.get(info.editorId);if(!o)return;o.userData.nativeId=info.nativeId;o.userData.parentId=info.parentEditorId??null});
  renderTree();renderInspector();
 }catch(error){log('Native entity list failed: '+String(error),'warn')}
}
// Gizmo drags and inspector typing produce a burst of transform edits:
// update the inspector immediately, coalesce the native pushes, and flush
// on drag end / field change so the native session gets the final value.
const transformPusher=createCoalescedPusher(o=>pushTransform(o));
function queueTransform(o){transformPusher.schedule(o)}
function flushTransform(o){transformPusher.flush(o??undefined)}
gizmo.addEventListener('dragging-changed',e=>{orbit.enabled=!e.value&&!playing;if(!e.value&&selected){flushTransform(selected);renderInspector()}});
gizmo.addEventListener('objectChange',()=>{if(!selected)return;renderInspector();queueTransform(selected)});
function log(s,type=''){const d=document.createElement('div');d.className=type;d.textContent='['+new Date().toLocaleTimeString()+'] '+s;$('console').prepend(d);$('logs').textContent=$('console').children.length}
function toast(s,error=false){const d=document.createElement('div');d.className='toast'+(error?' error':'');d.textContent=s;$('toasts').append(d);setTimeout(()=>d.remove(),3200)}
function blockSaving(reason){saveBlockedReason=reason;const button=$('save');button.disabled=true;button.title='Save blocked: the saved scene could not be loaded. Fix or remove Scenes/MainScene.roe.scene.json, then reopen the project.';log('Save blocked so the original scene file is not overwritten: '+reason,'error');toast('Scene could not be loaded. Saving is blocked to protect the original file.',true)}
function status(s){$('status').textContent=s}
function addObject(o,kind='Object',asset=null,stableId=null,parentId=null){o.userData.kind=kind;o.userData.id=stableId??++serial;o.userData.parentId=parentId;serial=Math.max(serial,Number(o.userData.id)||0);if(!o.name||o.name==='Object3D')o.name=kind+' '+serial;o.traverse(n=>{if(n.isMesh){n.castShadow=true;n.receiveShadow=true}});scene.add(o);objects.push(o);if(asset)o.userData.asset=asset;select(o);syncEntityToNative(o);return o}
function primitive(type){let g,m,n;if(type==='cube'){g=new THREE.BoxGeometry(1.5,1.5,1.5);n='Cube'}else if(type==='sphere'){g=new THREE.SphereGeometry(.8,32,20);n='Sphere'}else{g=new THREE.PlaneGeometry(8,8);n='Plane'}m=new THREE.MeshStandardMaterial({color:type==='plane'?0x657b94:0x77a8e8,roughness:.68});const o=new THREE.Mesh(g,m);o.name=n;if(type==='plane'){o.rotation.x=-Math.PI/2;o.position.y=.02}else o.position.y=.8;addObject(o,'Mesh');o.userData.primitiveType=type;log(n+' created.','ok')}
function select(o){selected=o;gizmo.detach();if(o&&!playing&&tool!=='select')gizmo.attach(o);renderTree();renderInspector();$('hint').classList.toggle('hide',objects.length>0);status(o?'Selected: '+o.name:'Ready · Drop a model into the viewport to import')}
function renderTree(){const root=$('tree'),q=$('search').value.toLowerCase();root.replaceChildren();const byId=new Map(objects.map(o=>[o.userData.id,o]));const depth=o=>{let d=0,cur=o,seen=new Set();while(cur.userData.parentId!=null&&byId.has(cur.userData.parentId)&&!seen.has(cur.userData.id)){seen.add(cur.userData.id);cur=byId.get(cur.userData.parentId);d++}return d};const visible=objects.filter(o=>o.name.toLowerCase().includes(q));[...visible].sort((a,b)=>depth(a)-depth(b)).forEach(o=>{const r=document.createElement('div');r.className='tree-row'+(o===selected?' selected':'');r.style.paddingLeft=(8+depth(o)*16)+'px';const sym=document.createElement('span');sym.textContent=o.isMesh?'◈':'▱';const name=document.createElement('span');name.textContent=o.name;const kind=document.createElement('small');kind.textContent=o.userData.kind;r.append(sym,name,kind);r.onclick=()=>select(o);root.append(r)});$('count').textContent=objects.length}
function vectorField(label,v,callback,step='.1'){const row=document.createElement('div');row.className='field';const cap=document.createElement('label');cap.textContent=label;const group=document.createElement('div');group.className='vec';['x','y','z'].forEach((axis,i)=>{const l=document.createElement('label'),tag=document.createElement('i'),input=document.createElement('input');tag.textContent=axis.toUpperCase();input.type='number';input.step=step;input.value=Number(v[axis].toFixed(3));const apply=()=>{const n=Number(input.value);if(!Number.isFinite(n))return;v[axis]=n;callback()};input.addEventListener('input',apply);input.addEventListener('change',()=>{apply();flushTransform()});l.append(tag,input);group.append(l)});row.append(cap,group);return row}
function renderInspector(){const root=$('inspect');root.replaceChildren();if(!selected){const e=document.createElement('div');e.className='empty';{const icon=document.createElement('b');icon.textContent='◉';const title=document.createElement('strong');title.textContent='No object selected';const hint=document.createElement('span');hint.textContent='Select an object in the Scene or Hierarchy to inspect its properties.';e.append(icon,title,hint)}root.append(e);return}
const name=document.createElement('input');name.className='object-name';name.value=selected.name;name.addEventListener('change',()=>{selected.name=name.value.trim()||'Object';name.value=selected.name;renderTree();status('Selected: '+selected.name)});root.append(name);
const section=document.createElement('section');section.className='component';const h=document.createElement('h4');h.textContent='▦  Transform';const body=document.createElement('div');body.className='component-body';
body.append(vectorField('Position',selected.position,()=>{selected.updateMatrixWorld(true);queueTransform(selected)}),vectorField('Rotation',{x:THREE.MathUtils.radToDeg(selected.rotation.x),y:THREE.MathUtils.radToDeg(selected.rotation.y),z:THREE.MathUtils.radToDeg(selected.rotation.z)},()=>{const f=body.querySelectorAll('.field:nth-child(2) input');selected.rotation.set(...[0,1,2].map(i=>THREE.MathUtils.degToRad(Number(f[i].value)||0)));selected.updateMatrixWorld(true);queueTransform(selected)},'1'),vectorField('Scale',selected.scale,()=>{selected.updateMatrixWorld(true);queueTransform(selected)}));section.append(h,body);root.append(section);
const parentSection=document.createElement('section');parentSection.className='component';const parentHeading=document.createElement('h4');parentHeading.textContent='◇  Parent';const parentBody=document.createElement('div');parentBody.className='component-body';const parentSelect=document.createElement('select');const noneOption=document.createElement('option');noneOption.value='';noneOption.textContent='(No parent)';parentSelect.append(noneOption);objects.filter(o=>o!==selected).forEach(o=>{const opt=document.createElement('option');opt.value=String(o.userData.id);opt.textContent=o.name;parentSelect.append(opt)});parentSelect.value=selected.userData.parentId!=null?String(selected.userData.parentId):'';parentSelect.addEventListener('change',async()=>{const target=selected;const next=parentSelect.value===''?null:Number(parentSelect.value);const previous=target.userData.parentId;if(!canReparent(objects,target.userData.id,next)){parentSelect.value=previous!=null?String(previous):'';toast('Parent change would create a cycle.',true);return}const reparent=id=>{const host=id!=null?objects.find(o=>o.userData.id===id):null;(host??scene).attach(target)};reparent(next);target.userData.parentId=next;renderTree();const ok=await syncParentToNative(target);if(ok){pushTransform(target)}else{reparent(previous);target.userData.parentId=previous;renderTree();renderInspector();toast('Parent change rejected by the native scene (cycle?).',true)}});parentBody.append(parentSelect);parentSection.append(parentHeading,parentBody);root.append(parentSection);
const parentObj=objects.find(o=>o.userData.id===selected.userData.parentId);
const materialSection=document.createElement('section');materialSection.className='component';const materialHeading=document.createElement('h4');materialHeading.textContent='▦  Material';const materialBody=document.createElement('div');materialBody.className='component-body';const currentMaterial=normalizeMaterial(selected.userData.material);const colorRow=document.createElement('div');colorRow.className='field';const colorLabel=document.createElement('label');colorLabel.textContent='Base Color';const colorInput=document.createElement('input');colorInput.type='color';colorInput.value=rgbaToHex(currentMaterial?.baseColor);colorInput.setAttribute('aria-label','Material base color');const alphaInput=document.createElement('input');alphaInput.type='range';alphaInput.min='0';alphaInput.max='1';alphaInput.step='0.01';alphaInput.value=String(currentMaterial?.baseColor[3]??1);alphaInput.title='Alpha';alphaInput.setAttribute('aria-label','Material alpha');const applyColor=()=>{const rgba=hexToRgba(colorInput.value,Number(alphaInput.value));if(rgba)applyMaterialEdit(selected,materialWithColor(selected.userData.material,rgba))};colorInput.addEventListener('input',applyColor);alphaInput.addEventListener('input',applyColor);colorRow.append(colorLabel,colorInput,alphaInput);const roughnessRow=document.createElement('div');roughnessRow.className='field';const roughnessLabel=document.createElement('label');roughnessLabel.textContent='Roughness';const currentRoughness=currentMaterial?.roughness??DEFAULT_MATERIAL_ROUGHNESS;const roughnessRange=document.createElement('input');roughnessRange.type='range';roughnessRange.min='0';roughnessRange.max='1';roughnessRange.step='0.01';roughnessRange.value=String(currentRoughness);roughnessRange.setAttribute('aria-label','Material roughness');const roughnessInput=document.createElement('input');roughnessInput.type='number';roughnessInput.min='0';roughnessInput.max='1';roughnessInput.step='0.01';roughnessInput.value=String(currentRoughness);roughnessInput.setAttribute('aria-label','Material roughness value');const applyRoughness=raw=>{const value=raw===''?NaN:Number(raw);const next=materialWithRoughness(selected.userData.material,value);if(!next){toast('Roughness must be between 0 and 1.',true);roughnessRange.value=String(currentRoughness);roughnessInput.value=String(currentRoughness);return}roughnessRange.value=String(next.roughness);roughnessInput.value=String(next.roughness);applyMaterialEdit(selected,next)};roughnessRange.addEventListener('input',()=>applyRoughness(roughnessRange.value));roughnessInput.addEventListener('change',()=>applyRoughness(roughnessInput.value));roughnessRow.append(roughnessLabel,roughnessRange,roughnessInput);const textureRow=document.createElement('div');textureRow.className='field';const textureLabel=document.createElement('label');textureLabel.textContent='Texture';const textureSelect=document.createElement('select');textureSelect.setAttribute('aria-label','Material texture');const noTexture=document.createElement('option');noTexture.value='';noTexture.textContent='(No texture)';textureSelect.append(noTexture);for(const asset of assets.filter(a=>classifyAsset(a.name)==='texture'&&a.sourcePath)){const opt=document.createElement('option');opt.value=asset.sourcePath;opt.textContent=asset.name;textureSelect.append(opt)}if(currentMaterial?.baseColorTexture&&![...textureSelect.options].some(o=>o.value===currentMaterial.baseColorTexture)){const opt=document.createElement('option');opt.value=currentMaterial.baseColorTexture;opt.textContent=currentMaterial.baseColorTexture;textureSelect.append(opt)}textureSelect.value=currentMaterial?.baseColorTexture||'';textureSelect.addEventListener('change',()=>applyMaterialEdit(selected,materialWithTexture(selected.userData.material,textureSelect.value||null)));textureRow.append(textureLabel,textureSelect);const clearButton=document.createElement('button');clearButton.className='secondary-button material-clear';clearButton.textContent='Clear Material';clearButton.onclick=()=>applyMaterialEdit(selected,null);materialBody.append(colorRow,roughnessRow,textureRow,clearButton);materialSection.append(materialHeading,materialBody);root.append(materialSection);appendSpriteSection(root);appendTextSection(root);

const physicsSection=document.createElement('section');physicsSection.className='component';const physicsHeading=document.createElement('h4');physicsHeading.textContent='⬢  Physics';const physicsBody=document.createElement('div');physicsBody.className='component-body';
{const current=normalizePhysics(selected.userData.physics);const toggleRow=document.createElement('div');toggleRow.className='field';const toggleLabel=document.createElement('label');toggleLabel.textContent='Enabled';const toggle=document.createElement('input');toggle.type='checkbox';toggle.checked=!!current;toggle.setAttribute('aria-label','Physics enabled');toggle.addEventListener('change',()=>{selected.userData.physics=toggle.checked?(selected.userData.sprite?normalizePhysics(spritePhysicsDefaults(selected.userData.sprite)):defaultPhysics(selected.userData.primitiveType)):null;renderInspector();status('Physics '+(toggle.checked?'enabled':'disabled')+': '+selected.name)});toggleRow.append(toggleLabel,toggle);physicsBody.append(toggleRow);
if(current){const edit=(patch)=>{selected.userData.physics=normalizePhysics({...current,...patch});};
const checkRow=(label,key)=>{const row=document.createElement('div');row.className='field';const cap=document.createElement('label');cap.textContent=label;const input=document.createElement('input');input.type='checkbox';input.checked=!!current[key];input.setAttribute('aria-label','Physics '+label);input.addEventListener('change',()=>edit({[key]:input.checked}));row.append(cap,input);return row};
const numberRow=(label,key,step)=>{const row=document.createElement('div');row.className='field';const cap=document.createElement('label');cap.textContent=label;const input=document.createElement('input');input.type='number';input.step=step;input.value=String(current[key]);input.setAttribute('aria-label','Physics '+label);input.addEventListener('change',()=>{edit({[key]:Number(input.value)});input.value=String(normalizePhysics(selected.userData.physics)[key])});row.append(cap,input);return row};
const shapeRow=document.createElement('div');shapeRow.className='field';const shapeLabel=document.createElement('label');shapeLabel.textContent='Shape';const shapeSelect=document.createElement('select');shapeSelect.setAttribute('aria-label','Physics shape');for(const shape of ['box','sphere']){const opt=document.createElement('option');opt.value=shape;opt.textContent=shape;shapeSelect.append(opt)}shapeSelect.value=current.shape;shapeSelect.addEventListener('change',()=>edit({shape:shapeSelect.value}));shapeRow.append(shapeLabel,shapeSelect);
physicsBody.append(checkRow('Static','static'),numberRow('Mass','mass','0.1'),numberRow('Restitution','restitution','0.05'),numberRow('Friction','friction','0.05'),shapeRow)}}
physicsSection.append(physicsHeading,physicsBody);root.append(physicsSection);
const info=document.createElement('section');info.className='component';{const h=document.createElement('h4');h.textContent='◇  Object Information';const body=document.createElement('div');body.className='component-body status';/* Names/paths from the scene file are text, never markup. */const lines=['Type: '+selected.userData.kind,'Children: '+selected.children.length,'Parent: '+(parentObj?parentObj.name:'—'),'Native entity: '+(selected.userData.nativeId??'—')];if(selected.userData.asset)lines.push('Source: '+(selected.userData.asset.sourcePath||selected.userData.asset.name));lines.forEach((line,i)=>{if(i)body.append(document.createElement('br'));body.append(document.createTextNode(line))});info.append(h,body)}root.append(info)}

// ---- 2D sprite / text (v0.7) ----
// Editor state lives in userData.sprite / userData.text in document
// shape. A flat preview plane shows the picture/label in the viewport;
// the native viewport draws the real thing through the overlay path.
function pushSpriteToNative(o){
  const invoke=tauriInvoke();
  if(!invoke||!projectPath()||o.userData.nativeId==null)return;
  invoke('native_set_sprite',{editorId:o.userData.id,
    sprite:spriteToDocument(o.userData.sprite)})
    .catch(error=>log('Native sprite sync failed: '+String(error),'error'));
}
function pushTextToNative(o){
  const invoke=tauriInvoke();
  if(!invoke||!projectPath()||o.userData.nativeId==null)return;
  invoke('native_set_text',{editorId:o.userData.id,
    text:textToDocument(o.userData.text)})
    .catch(error=>log('Native text sync failed: '+String(error),'error'));
}
async function spritePreviewUrl(reference){
  const asset=assets.find(a=>a.sourcePath===reference);
  if(asset?.objectUrl)return asset.objectUrl;
  const invoke=tauriInvoke();
  if(invoke&&projectPath()){
    try{
      const b64=await invoke('read_asset_file',
        {projectPath:projectPath(),relativePath:reference});
      const ext=reference.split('.').pop().toLowerCase();
      const type=ext==='png'?'image/png'
        :ext==='jpg'||ext==='jpeg'?'image/jpeg':'image/bmp';
      return URL.createObjectURL(base64ToBlob(b64,type));
    }catch(error){
      log('Sprite preview unavailable for '+reference+': '+String(error),'warn');
    }
  }
  return null;
}
function refreshSpritePreview(o){
  const old=o.getObjectByName('__roeSpritePreview');
  if(old){o.remove(old);old.geometry?.dispose();old.material?.map?.dispose();old.material?.dispose()}
  const sprite=normalizeSprite(o.userData.sprite);
  if(!sprite)return;
  const plane=new THREE.Mesh(
    new THREE.PlaneGeometry(sprite.size[0],sprite.size[1]),
    new THREE.MeshBasicMaterial({color:0x9fd0ff,transparent:true,
      opacity:.85,side:THREE.DoubleSide}));
  plane.name='__roeSpritePreview';
  o.add(plane);
  spritePreviewUrl(sprite.texture).then(url=>{
    if(!url||plane.parent!==o)return;
    new THREE.TextureLoader().load(url,texture=>{
      texture.colorSpace=THREE.SRGBColorSpace;
      plane.material.map=texture;
      plane.material.color.set(0xffffff);
      plane.material.opacity=1;
      plane.material.needsUpdate=true;
    },undefined,()=>log('Sprite preview could not decode '+sprite.texture
      +' (native viewport still applies it).','warn'));
  });
}
function refreshTextPreview(o){
  const old=o.getObjectByName('__roeTextPreview');
  if(old){o.remove(old);old.geometry?.dispose();old.material?.map?.dispose();old.material?.dispose()}
  const text=normalizeText(o.userData.text);
  if(!text)return;
  // Editor preview only: the native side rasterizes its own glyph table.
  const canvas=document.createElement('canvas');
  canvas.width=Math.max(16,text.text.length*24);
  canvas.height=40;
  const ctx=canvas.getContext('2d');
  const c=text.color;
  ctx.fillStyle=`rgba(${Math.round(c[0]*255)},${Math.round(c[1]*255)},${Math.round(c[2]*255)},${c[3]})`;
  ctx.font='bold 32px monospace';
  ctx.textAlign='center';ctx.textBaseline='middle';
  ctx.fillText(text.text,canvas.width/2,canvas.height/2);
  const texture=new THREE.CanvasTexture(canvas);
  texture.colorSpace=THREE.SRGBColorSpace;
  const plane=new THREE.Mesh(
    new THREE.PlaneGeometry(textWorldWidth(text.text,text.size),text.size),
    new THREE.MeshBasicMaterial({map:texture,transparent:true,
      side:THREE.DoubleSide}));
  plane.name='__roeTextPreview';
  o.add(plane);
}
function applySpriteEdit(o,sprite){
  o.userData.sprite=normalizeSprite(sprite);
  refreshSpritePreview(o);
  pushSpriteToNative(o);
  renderInspector();
  status('2D sprite updated: '+o.name);
}
function applyTextEdit(o,text){
  o.userData.text=normalizeText(text);
  refreshTextPreview(o);
  pushTextToNative(o);
  renderInspector();
  status('Text updated: '+o.name);
}
function placeSprite(asset){
  const reference=asset?.sourcePath||'';
  const error=spriteReferenceError(reference);
  if(error){
    toast('2Dに置くには、プロジェクトの Assets に保存された画像が必要です。',true);
    log('Sprite placement needs an image saved under Assets/: '+asset?.name,'warn');
    return null;
  }
  const o=new THREE.Group();
  o.name=asset.name.replace(/\.[^.]+$/,'')||'Sprite';
  o.position.set(0,1,0);
  o.userData.sprite=defaultSprite(reference);
  addObject(o,'2D Sprite',asset);
  refreshSpritePreview(o);
  pushSpriteToNative(o);
  log('Placed 2D sprite '+asset.name+'.','ok');
  return o;
}
function addTextObject(){
  const o=new THREE.Group();
  o.name='Text';
  o.position.set(0,2,0);
  o.userData.text=defaultText();
  addObject(o,'2D Text');
  refreshTextPreview(o);
  pushTextToNative(o);
  log('Text created. Edit it in the Inspector (ASCII letters/digits/symbols).','ok');
  return o;
}
function inspectorSection(root,title){
  const section=document.createElement('section');
  section.className='component';
  const h=document.createElement('h4');h.textContent=title;
  const body=document.createElement('div');body.className='component-body';
  section.append(h,body);root.append(section);
  return body;
}
function fieldRow(label,control){
  const row=document.createElement('div');row.className='field';
  const cap=document.createElement('label');cap.textContent=label;
  row.append(cap,control);return row;
}
function appendSpriteSection(root){
  const body=inspectorSection(root,'▦  2D Sprite（2D絵）');
  const current=normalizeSprite(selected.userData.sprite);
  const toggle=document.createElement('input');
  toggle.type='checkbox';toggle.checked=!!current;
  toggle.setAttribute('aria-label','2D sprite enabled');
  toggle.addEventListener('change',()=>{
    if(!toggle.checked){applySpriteEdit(selected,null);return}
    const first=assets.find(a=>classifyAsset(a.name)==='texture'&&a.sourcePath);
    if(!first){
      toggle.checked=false;
      toast('先に画像をインポートしてください。',true);
      return;
    }
    applySpriteEdit(selected,defaultSprite(first.sourcePath));
  });
  body.append(fieldRow('Enabled（有効）',toggle));
  if(!current)return;
  const select=document.createElement('select');
  select.setAttribute('aria-label','2D sprite image');
  for(const asset of assets.filter(a=>classifyAsset(a.name)==='texture'&&a.sourcePath)){
    const opt=document.createElement('option');
    opt.value=asset.sourcePath;opt.textContent=asset.name;select.append(opt);
  }
  if(![...select.options].some(o=>o.value===current.texture)){
    const opt=document.createElement('option');
    opt.value=current.texture;opt.textContent=current.texture;select.append(opt);
  }
  select.value=current.texture;
  select.addEventListener('change',()=>
    applySpriteEdit(selected,{...current,texture:select.value}));
  body.append(fieldRow('Image（画像）',select));
  const number=(label,value,step,apply)=>{
    const input=document.createElement('input');
    input.type='number';input.step=step;input.value=String(value);
    input.setAttribute('aria-label','2D sprite '+label);
    input.addEventListener('change',()=>apply(Number(input.value)));
    return fieldRow(label,input);
  };
  body.append(
    number('Width（幅）',current.size[0],'0.1',
      v=>applySpriteEdit(selected,{...current,size:[v,current.size[1]]})),
    number('Height（高さ）',current.size[1],'0.1',
      v=>applySpriteEdit(selected,{...current,size:[current.size[0],v]})),
    number('Order（重なり順）',current.order,'1',
      v=>applySpriteEdit(selected,{...current,order:v})));
  const hint=document.createElement('div');
  hint.textContent='回転は Transform の Rotation Z で回します。';
  body.append(hint);
}
function appendTextSection(root){
  const body=inspectorSection(root,'T  Text（文字）');
  const current=normalizeText(selected.userData.text);
  const toggle=document.createElement('input');
  toggle.type='checkbox';toggle.checked=!!current;
  toggle.setAttribute('aria-label','Text enabled');
  toggle.addEventListener('change',()=>
    applyTextEdit(selected,toggle.checked?defaultText():null));
  body.append(fieldRow('Enabled（有効）',toggle));
  if(!current)return;
  const content=document.createElement('input');
  content.type='text';content.value=current.text;
  content.setAttribute('aria-label','Text content');
  content.addEventListener('change',()=>{
    const error=textContentError(content.value);
    if(error){toast(error,true);content.value=current.text;return}
    applyTextEdit(selected,{...current,text:content.value});
  });
  body.append(fieldRow('Text（内容）',content));
  const number=(label,value,step,apply)=>{
    const input=document.createElement('input');
    input.type='number';input.step=step;input.value=String(value);
    input.setAttribute('aria-label','Text '+label);
    input.addEventListener('change',()=>apply(Number(input.value)));
    return fieldRow(label,input);
  };
  body.append(
    number('Size（大きさ）',current.size,'0.1',
      v=>applyTextEdit(selected,{...current,size:v})),
    number('Order（重なり順）',current.order,'1',
      v=>applyTextEdit(selected,{...current,order:v})));
  const color=document.createElement('input');
  color.type='color';color.value=rgbaToHex(current.color);
  color.setAttribute('aria-label','Text color');
  color.addEventListener('input',()=>{
    const rgba=hexToRgba(color.value,current.color[3]);
    if(rgba)applyTextEdit(selected,{...current,color:rgba});
  });
  body.append(fieldRow('Color（色）',color));
  const hint=document.createElement('div');
  hint.textContent='今は英数字と記号だけ（日本語は未対応）。';
  body.append(hint);
}

function frame(o){const b=new THREE.Box3().setFromObject(o);if(b.isEmpty())return;const s=b.getSize(new THREE.Vector3()),c=b.getCenter(new THREE.Vector3()),r=Math.max(s.x,s.y,s.z,1);orbit.target.copy(c);camera.position.copy(c).add(new THREE.Vector3(r*1.7,r*1.15,r*1.9));camera.near=Math.max(r/1000,.01);camera.far=Math.max(r*100,1000);camera.updateProjectionMatrix();orbit.update()}
function setTool(t){tool=t;document.querySelectorAll('[data-tool]').forEach(b=>b.classList.toggle('active',b.dataset.tool===t));gizmo.setMode(t==='translate'?'translate':t==='rotate'?'rotate':'scale');if(t==='select')gizmo.detach();else if(selected&&!playing)gizmo.attach(selected);view.focus()}
function renderAssets(){const root=$('assets');root.replaceChildren();const q=$('assetsearch').value.toLowerCase(),items=assets.filter(a=>a.name.toLowerCase().includes(q));if(!items.length){const e=document.createElement('div');e.className='empty';{const icon=document.createElement('b');icon.textContent='▧';const title=document.createElement('strong');title.textContent=assets.length?'No matching assets':'No assets yet';const hint=document.createElement('span');hint.textContent='Import a model or texture to begin.';e.append(icon,title,hint)}if(!assets.length){const b=document.createElement('button');b.className='primary';b.textContent='Import Asset';b.onclick=()=>$('files').click();e.append(b)}root.append(e);return}for(const group of groupAssets(items)){const heading=document.createElement('div');heading.className='asset-group';heading.textContent=group.label;root.append(heading);const grid=document.createElement('div');grid.className='asset-grid';for(const a of group.items){const card=document.createElement('div');card.className='asset-card';card.draggable=true;card.title=a.sourcePath||a.name;const icon=document.createElement('span');icon.className='asset-icon';icon.textContent=group.kind==='texture'?'▦':group.kind==='model'?'◈':'▤';const n=document.createElement('b');n.textContent=a.name;const m=document.createElement('small');m.textContent=a.format+' · '+(a.size>=1048576?(a.size/1048576).toFixed(1)+' MB':Math.max(1,Math.round(a.size/1024))+' KB');card.append(icon,n,m);if(group.kind==='texture'){const place=document.createElement('button');place.className='secondary-button sprite-place';place.textContent='2Dに置く';place.title='この画像を2D絵としてシーンに置く';place.onclick=e=>{e.stopPropagation();placeSprite(a)};card.append(place)}card.onclick=()=>{const o=objects.find(x=>x.userData.asset===a);if(o){select(o);frame(o)}else if(group.kind==='model'){placeAsset(a)}else if(group.kind==='texture'&&selected){applyMaterialEdit(selected,materialWithTexture(selected.userData.material,a.sourcePath))}};card.ondragstart=e=>{e.dataTransfer.setData('text/plain',assetDragPayload(a));e.dataTransfer.effectAllowed='copy'};grid.append(card)}root.append(grid)}}
async function refreshAssetListing(){const invoke=tauriInvoke();if(!invoke||!projectPath()){renderAssets();return}try{const listed=await invoke('list_project_assets',{projectPath:projectPath()});const merged=mergeAssetListing(listed,assets);assets.length=0;assets.push(...merged)}catch(error){log('Asset listing failed: '+String(error),'warn')}renderAssets()}
async function placeAsset(asset){if(!asset||classifyAsset(asset.name)!=='model')return;if(asset.root){const copy=asset.root.clone(true);copy.name=asset.root.name+' Copy';addObject(copy,'Imported Model',asset);frame(copy);log('Placed '+asset.name+' in the Scene.','ok');return}const ext=asset.name.split('.').pop().toLowerCase();try{const model=await loadModelFromSource(asset.sourcePath,ext);model.name=asset.name.replace(/\.[^.]+$/,'');asset.root=model;addObject(model,'Imported Model',asset);frame(model);log('Placed '+asset.name+' in the Scene.','ok')}catch(error){log('Could not place '+asset.name+': '+String(error),'error');toast('Could not place asset. See Console for details.',true)}}
function pushMaterialToNative(o){const invoke=tauriInvoke();if(!invoke||!projectPath()||o.userData.nativeId==null)return;invoke('native_set_material',{editorId:o.userData.id,material:materialForDocument(o.userData.material)}).catch(error=>log('Native material sync failed: '+String(error),'error'))}
function applyMaterialPreview(o){const material=normalizeMaterial(o.userData.material);o.traverse(n=>{if(!n.isMesh||!n.material)return;if(material){const c=material.baseColor;n.material.color?.setRGB(c[0],c[1],c[2]);n.material.transparent=c[3]<1;n.material.opacity=c[3];if(typeof n.material.roughness==='number')n.material.roughness=material.roughness}});if(material?.baseColorTexture)loadTexturePreview(o,material.baseColorTexture)}
async function loadTexturePreview(o,reference){const asset=assets.find(a=>a.sourcePath===reference);let url=asset?.objectUrl||null;const invoke=tauriInvoke();if(!url&&invoke&&projectPath()){try{const b64=await invoke('read_asset_file',{projectPath:projectPath(),relativePath:reference});const ext=reference.split('.').pop().toLowerCase();const type=ext==='png'?'image/png':ext==='jpg'||ext==='jpeg'?'image/jpeg':'image/bmp';url=URL.createObjectURL(base64ToBlob(b64,type))}catch(error){log('Texture preview unavailable for '+reference+': '+String(error),'warn');return}}if(!url)return;new THREE.TextureLoader().load(url,texture=>{texture.colorSpace=THREE.SRGBColorSpace;o.traverse(n=>{if(n.isMesh&&n.material){n.material.map=texture;n.material.needsUpdate=true}})},undefined,()=>log('Texture preview could not decode '+reference+' (native viewport still applies it).','warn'))}
function applyMaterialEdit(o,material){o.userData.material=normalizeMaterial(material);applyMaterialPreview(o);pushMaterialToNative(o);renderInspector();status('Material updated: '+o.name)}
async function importFile(file){const ext=file.name.split('.').pop().toLowerCase();const kind=classifyAsset(file.name);if(kind==='other'){log('Unsupported asset: '+file.name,'error');toast('Choose a GLB, glTF, FBX model or a PNG, BMP, PPM, JPG texture.',true);return}let sourcePath=null;const invoke=tauriInvoke();if(invoke&&projectPath()){try{const b64=await fileToBase64(file);sourcePath=await invoke('save_asset_file',{projectPath:projectPath(),fileName:file.name,dataBase64:b64});log('Saved asset to '+sourcePath+'.','ok')}catch(error){log('Asset copy to project failed (importing for this session only): '+String(error),'warn')}}if(kind==='texture'){const asset={name:file.name,format:ext.toUpperCase(),size:file.size,sourcePath,objectUrl:URL.createObjectURL(file)};if(!assets.some(a=>a.sourcePath&&a.sourcePath===sourcePath))assets.push(asset);renderAssets();log('Imported texture '+file.name+'. Select an object, then click the texture or pick it in the Inspector material section.','ok');toast('Imported '+file.name);return}const url=URL.createObjectURL(file),loader=ext==='fbx'?new FBXLoader():new GLTFLoader();log('Importing '+file.name+'…');loader.load(url,result=>{const model=ext==='fbx'?result:result.scene;model.name=file.name.replace(/\.[^.]+$/,'');const asset={name:file.name,format:ext.toUpperCase(),size:file.size,sourcePath,root:model};if(!assets.some(a=>a.sourcePath&&a.sourcePath===sourcePath))assets.push(asset);else Object.assign(assets.find(a=>a.sourcePath===sourcePath),{root:model});addObject(model,'Imported Model',asset);renderAssets();frame(model);log('Imported '+file.name+' successfully.','ok');toast('Imported '+file.name);URL.revokeObjectURL(url)},undefined,error=>{log('Import failed: '+(error?.message||file.name),'error');toast('Import failed. See Console for details.',true);URL.revokeObjectURL(url)})}
async function startPlay(){
 flushTransform();
 snapshot=objects.map(o=>({o,p:o.position.clone(),r:o.rotation.clone(),s:o.scale.clone()}));
 const document=sceneDocument();
 const invoke=tauriInvoke();
 playNative=false;playSim=null;
 if(invoke&&projectPath()){
  try{await invoke('physics_play_start',{sceneJson:JSON.stringify(document),targetId:selected?.userData.id??0,projectPath:projectPath()});playNative=true}
  catch(error){
   // A scene with scripts must not silently fall back to the preview
   // simulation: the script error (with its .omni line) is the result.
   if(document.objects.some(o=>o.script))throw error;
   log('Native play unavailable, using preview simulation: '+String(error),'warn')}
 }
 if(!playNative){
  playSim=createPlaySimulation(document.objects.map(o=>({id:o.id,position:o.position,scale:o.scale,parent:o.parent,physics:normalizePhysics(o.physics),sprite:spriteFromDocument(o.sprite)})),selected?.userData.id??null);
 }
 playing=true;paused=false;playKeys.clear();lastPlayTime=performance.now();
 log('Play started ('+(playNative?'native physics':'preview simulation')+'); WASD moves, Space jumps, Stop restores.','ok');
}
function stopPlay(){
 const invoke=tauriInvoke();
 if(playNative&&invoke)invoke('physics_play_stop',{}).catch(()=>{});
 playNative=false;playSim=null;playKeys.clear();
 if(snapshot){snapshot.forEach(x=>{x.o.position.copy(x.p);x.o.rotation.copy(x.r);x.o.scale.copy(x.s)});const restored=snapshot;snapshot=null;restored.forEach(x=>pushTransform(x.o))}
 playing=false;paused=false;
 if(selected&&tool!=='select')gizmo.attach(selected);
 renderInspector();
 log('Play stopped; transforms restored.','ok');
}
function playMode(on){
 if(on&&!playing){startPlay().then(updatePlayUi).catch(error=>{log('Play failed: '+String(error),'error');playing=false;updatePlayUi()});return}
 if(!on&&playing)stopPlay();
 updatePlayUi();
}
function updatePlayUi(){
 document.body.classList.toggle('playing',playing);
 $('play').classList.toggle('running',playing);
 $('play').textContent=playing?'■ Stop':'▶ Play';
 $('pause').disabled=$('stop').disabled=!playing;
 orbit.enabled=!playing;gizmo.detach();
}
function applyPlayPositions(positions){
 const byId=new Map(objects.map(o=>[o.userData.id,o]));
 for(const item of positions){const o=byId.get(item.id);if(o&&Array.isArray(item.position))o.position.fromArray(item.position)}
}
function stepPlay(now){
 if(!playing||paused){lastPlayTime=now;return}
 const dt=Math.min(0.05,Math.max(0.001,(now-lastPlayTime)/1000));lastPlayTime=now;
 if(playSim){if(playSim.step(dt,playKeys))applyPlayPositions(playSim.positions());return}
 if(playNative&&!playStepBusy){
  playStepBusy=true;
  tauriInvoke()('physics_play_step',{dt,inputMask:inputMask(playKeys)})
   .then(async positions=>{if(!playing)return;applyPlayPositions(positions);
    const textNames=objects.filter(o=>o.userData.text).map(o=>o.name);
    const state=await tauriInvoke()('physics_play_script_state',{textNames}).catch(()=>null);
    if(state&&playing){for(const line of state.logs)log(line);
     for(const item of state.texts){const o=objects.find(x=>x.name===item.name);
      if(o&&o.userData.text&&item.text&&o.userData.text.text!==item.text){o.userData.text.text=item.text;refreshTextPreview(o)}}}})
   .catch(error=>log('Native play step failed: '+String(error),'error'))
   .finally(()=>{playStepBusy=false});
 }
}
function sceneDocument(){return mergeSceneExtras({format:'roe-scene-preview',version:3,viewport:{cameraPosition:camera.position.toArray(),orbitTarget:orbit.target.toArray(),gridVisible:grid.visible},objects:objects.map(o=>({name:o.name,type:o.userData.kind,primitiveType:o.userData.primitiveType||null,position:o.position.toArray(),rotation:[o.rotation.x,o.rotation.y,o.rotation.z],scale:o.scale.toArray(),source:o.userData.asset?.sourcePath||null,parent:o.userData.parentId??null,id:o.userData.id,material:materialForDocument(o.userData.material),physics:physicsForDocument(o.userData.physics),sprite:spriteToDocument(o.userData.sprite),text:textToDocument(o.userData.text),...(o.userData.script?{script:o.userData.script}:{}),...(o.userData.group?{group:o.userData.group}:{})}))},sceneExtras)}
async function launchNativeViewport(){const invoke=tauriInvoke(),project=projectPath();if(!invoke||!project){log('Native viewport needs the desktop editor with an open project (browser preview cannot launch it).','error');toast('Native viewport is unavailable in browser preview.',true);return}try{const exe=await invoke('launch_native_viewport',{projectPath:project,sceneJson:JSON.stringify(sceneDocument())});log('Native viewport launched: '+exe,'ok');toast('Native viewport opened')}catch(error){log('Native viewport launch failed: '+String(error),'error');toast('Native viewport not launched. See Console.',true)}}
async function save(){if(saveBlockedReason){log('Save blocked: '+saveBlockedReason,'error');toast('Saving is blocked: the saved scene could not be loaded.',true);return}const data=sceneDocument(),json=JSON.stringify(data,null,2),projectPath=projectQuery.get('path')||'';if(window.__TAURI_INTERNALS__?.invoke&&projectPath){try{const nativeCount=await window.__TAURI_INTERNALS__.invoke('save_scene',{projectPath,sceneJson:json});log('Native C++ scene synchronized: '+nativeCount+' entities.','ok');log('Scene saved to project/Scenes/MainScene.roe.scene.json.','ok');await refreshNativeIds();toast('Scene saved to project');return}catch(error){log('Native scene save failed: '+String(error),'error');toast('Could not save project scene.',true);return}}const url=URL.createObjectURL(new Blob([json],{type:'application/json'}));const a=document.createElement('a');a.href=url;a.download='MainScene.roe.scene.json';a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);log('Scene layout exported as JSON (browser preview).','ok');toast('Scene exported')}
function size(){const w=Math.max(1,view.clientWidth),h=Math.max(1,view.clientHeight);renderer.setSize(w,h,false);camera.aspect=w/h;camera.updateProjectionMatrix()}new ResizeObserver(size).observe(view);size();
$('text-add').onclick=()=>addTextObject();$('sprite-add').onclick=()=>{const first=assets.find(a=>classifyAsset(a.name)==='texture'&&a.sourcePath);if(first)placeSprite(first);else{toast('先に画像をインポートして、素材一覧の「2Dに置く」を押してください。',true);log('Import a texture first, then use 2Dに置く on its asset card.','warn')}};$('cube').onclick=()=>primitive('cube');$('sphere').onclick=()=>primitive('sphere');$('plane').onclick=()=>primitive('plane');$('empty').onclick=()=>{const o=new THREE.Group();o.name='Empty Object';addObject(o,'Empty');log('Empty object created.')};
$('import').onclick=$('import2').onclick=$('emptyimport').onclick=()=>$('files').click();$('files').onchange=e=>{[...e.target.files].forEach(importFile);e.target.value=''};$('search').oninput=renderTree;$('assetsearch').oninput=renderAssets;$('save').onclick=save;$('native-viewport').onclick=launchNativeViewport;$('play').onclick=()=>playMode(!playing);$('stop').onclick=()=>playMode(false);$('pause').onclick=()=>{paused=!paused;$('pause').textContent=paused?'▶':'Ⅱ';log(paused?'Play preview paused.':'Play preview resumed.')};$('grid').onclick=()=>{grid.visible=axes.visible=!grid.visible};$('focus').onclick=()=>selected&&frame(selected);$('list').onclick=()=>{listMode=!listMode;$('assets').classList.toggle('list-mode',listMode)};document.querySelectorAll('[data-tool]').forEach(b=>b.onclick=()=>setTool(b.dataset.tool));
document.querySelectorAll('[data-tab]').forEach(b=>b.onclick=()=>{const tab=b.dataset.tab;document.querySelectorAll('[data-tab]').forEach(x=>x.classList.toggle('active',x===b));$('console').classList.toggle('hidden',tab!=='console');$('build-output').classList.toggle('hidden',tab!=='output')});
view.ondragover=e=>{e.preventDefault();view.classList.add('dragover')};view.ondragleave=()=>view.classList.remove('dragover');function handleDrop(e){e.preventDefault();view.classList.remove('dragover');if(e.dataTransfer.files.length){[...e.dataTransfer.files].forEach(importFile);return}const asset=findDraggedAsset(assets,e.dataTransfer.getData('text/plain'));if(asset&&classifyAsset(asset.name)==='model'){placeAsset(asset)}else if(asset&&classifyAsset(asset.name)==='texture'){if(selected)applyMaterialEdit(selected,materialWithTexture(selected.userData.material,asset.sourcePath));else placeSprite(asset)}}view.ondrop=handleDrop;$('assets').ondragover=e=>e.preventDefault();$('assets').ondrop=e=>{if(e.dataTransfer.files.length){e.preventDefault();[...e.dataTransfer.files].forEach(importFile)}};
window.addEventListener('keydown',e=>{if(e.target.matches('input,textarea,select'))return;const k=e.key.toLowerCase();if(playing){if(['w','a','s','d',' '].includes(k)){playKeys.add(k);e.preventDefault()}if(e.key==='Escape')playMode(false);return}if(k==='q')setTool('select');if(k==='w')setTool('translate');if(k==='e')setTool('rotate');if(k==='r')setTool('scale');if(k==='f'&&selected)frame(selected);if(k==='delete'&&selected&&!playing){const gone=selected;const subtree=new Set(collectSubtreeIds(objects,gone.userData.id));for(const o of objects.filter(x=>subtree.has(x.userData.id)))o.removeFromParent();for(let i=objects.length-1;i>=0;i--)if(subtree.has(objects[i].userData.id))objects.splice(i,1);flushTransform();selected=null;gizmo.detach();renderTree();renderInspector();status('Ready · Drop a model into the viewport to import');$('hint').classList.toggle('hide',objects.length>0);if(window.__TAURI_INTERNALS__?.invoke&&projectQuery.get('path')){window.__TAURI_INTERNALS__.invoke('native_destroy_entity',{editorId:gone.userData.id}).catch(error=>log('Native entity destroy failed: '+String(error),'error'))}log(subtree.size>1?'Object and '+(subtree.size-1)+' descendant(s) deleted.':'Object deleted.')}if((e.ctrlKey||e.metaKey)&&k==='s'){e.preventDefault();save()}if(e.key==='Escape'){if(playing)playMode(false);else select(null)}});
window.addEventListener('keyup',e=>playKeys.delete(e.key.toLowerCase()));
// Editor-embedded native viewport (v0.8): the engine presents
// directly inside this pane (Metal on macOS, Vulkan child window on
// Windows/Linux), replacing the Three.js picture. The native child
// view passes pointer events through, so orbit, selection and gizmo
// dragging keep working underneath, while the native picture draws
// the selection outline and gizmo handles itself. Where embedding is
// unavailable the preview stays and is labeled as a preview, with
// the reason in the console.
const embeddedViewport={state:'unknown',busy:false,sceneSignature:'',sceneSentAt:0,message:''};
async function renderEmbeddedViewport(now){
 const invoke=tauriInvoke();
 if(!invoke||embeddedViewport.busy||embeddedViewport.state==='failed')return;
 const rect=view.getBoundingClientRect();
 if(rect.width<2||rect.height<2)return;
 const document=sceneDocument();
 const signature=JSON.stringify(document.objects)+'|'+projectPath();
 const sceneChanged=signature!==embeddedViewport.sceneSignature;
 const sendScene=sceneChanged&&(embeddedViewport.state!=='native'||now-embeddedViewport.sceneSentAt>=100);
 embeddedViewport.busy=true;
 try{
  const result=await invoke('embedded_viewport_render',{
   rect:{x:rect.left,y:rect.top,width:rect.width,height:rect.height},
   sceneJson:sendScene?JSON.stringify(document):null,
   projectPath:projectPath(),
   cameraPosition:camera.position.toArray(),
   cameraTarget:orbit.target.toArray(),
   selectedId:selected&&!playing?selected.userData.id:null,
   tool:playing?'select':tool});
  if(sendScene){embeddedViewport.sceneSignature=signature;embeddedViewport.sceneSentAt=now}
  if(result.message&&result.message!==embeddedViewport.message){
   embeddedViewport.message=result.message;
   result.message.split('\n').forEach(line=>log('Native viewport: '+line,'warn'));
  }
  if(embeddedViewport.state!=='native'){
   embeddedViewport.state='native';
   renderer.domElement.style.visibility='hidden';
   $('hint').classList.add('hide');
   $('viewport-backend').textContent=result.backend||'Native';
   log('Embedded native viewport presenting in the scene pane ('+result.draw_count+' draws). Three.js picture replaced.','ok');
  }
 }catch(error){
  embeddedViewport.state='failed';
  $('viewport-backend').textContent='Three.js preview';
  log('Embedded native viewport unavailable: '+String(error),'error');
 }finally{embeddedViewport.busy=false}
}
function animate(now=performance.now()){requestAnimationFrame(animate);stepPlay(now);if(!paused){orbit.update();if(embeddedViewport.state!=='native')renderer.render(scene,camera);renderEmbeddedViewport(now)}$('campos').textContent='Camera · '+camera.position.toArray().map(v=>v.toFixed(1)).join(', ')}animate();
const projectQuery=new URLSearchParams(location.search);
const activeProject=projectQuery.get('project')||'Untitled Project';
document.querySelector('.project-label span:nth-child(2)').textContent=activeProject;
document.title='Real Omni Engine — '+activeProject;
log('3D viewport ready. Import GLB, glTF or FBX models.','ok');
status('Ready · Drop a model into the viewport to import');
async function loadSavedScene(){const projectPath=projectQuery.get('path')||'';if(!window.__TAURI_INTERNALS__?.invoke||!projectPath)return;try{await window.__TAURI_INTERNALS__.invoke('native_scene_open',{projectPath}).catch(error=>log('Native scene session open failed: '+String(error),'warn'));const raw=await window.__TAURI_INTERNALS__.invoke('load_scene',{projectPath}),data=JSON.parse(raw);if(data.format!=='roe-scene-preview'||!Array.isArray(data.objects)){blockSaving('Unsupported saved scene document');return}sceneExtras=collectSceneExtras(data);if(data.version>=2&&data.viewport){if(Array.isArray(data.viewport.cameraPosition))camera.position.fromArray(data.viewport.cameraPosition);if(Array.isArray(data.viewport.orbitTarget))orbit.target.fromArray(data.viewport.orbitTarget);if(typeof data.viewport.gridVisible==='boolean')grid.visible=axes.visible=data.viewport.gridVisible;camera.updateProjectionMatrix();orbit.update()}for(const item of data.objects){let o;if(item.primitiveType==='cube'||item.primitiveType==='sphere'||item.primitiveType==='plane'){let g,m;if(item.primitiveType==='cube')g=new THREE.BoxGeometry(1.5,1.5,1.5);else if(item.primitiveType==='sphere')g=new THREE.SphereGeometry(.8,32,20);else g=new THREE.PlaneGeometry(8,8);m=new THREE.MeshStandardMaterial({color:item.primitiveType==='plane'?0x657b94:0x77a8e8,roughness:.68});o=new THREE.Mesh(g,m);o.userData.primitiveType=item.primitiveType}else{o=new THREE.Group();if(item.source){const source=item.source,ext=String(source).split('.').pop().toLowerCase();const asset=preservedModelAsset(source);o.userData.asset=asset;if(!assets.some(a=>a.sourcePath===source))assets.push(asset);loadModelFromSource(source,ext).then(model=>{model.name=item.name||'Object';model.traverse(n=>{if(n.isMesh){n.castShadow=true;n.receiveShadow=true}});o.add(model);asset.root=model;renderAssets();if(selected===o)renderInspector();log('Reloaded imported model: '+source+'.','ok')}).catch(()=>log('Asset reference could not be reloaded; keeping the reference so saving does not erase it: '+source,'warn'))}}o.name=item.name||'Object';o.userData.material=normalizeMaterial(item.material);o.userData.physics=normalizePhysics(item.physics);o.userData.sprite=spriteFromDocument(item.sprite);o.userData.text=textFromDocument(item.text);o.userData.script=typeof item.script==='string'?item.script:null;o.userData.group=typeof item.group==='string'?item.group:null;addObject(o,item.type||'Object',null,item.id??null,item.parent??null);refreshSpritePreview(o);refreshTextPreview(o);if(o.isMesh&&o.userData.material){const c=o.userData.material.baseColor;o.material.color.setRGB(c[0],c[1],c[2]);if(typeof o.material.roughness==='number')o.material.roughness=o.userData.material.roughness}if(Array.isArray(item.position))o.position.fromArray(item.position);if(Array.isArray(item.rotation))o.rotation.set(...item.rotation);if(Array.isArray(item.scale))o.scale.fromArray(item.scale)}{const byId=new Map(objects.map(o=>[o.userData.id,o]));scene.updateMatrixWorld(true);for(const o of objects){const host=o.userData.parentId!=null?byId.get(o.userData.parentId):null;if(!host||host===o)continue;if(data.version>=3)host.add(o);else host.attach(o)}scene.updateMatrixWorld(true);for(const o of objects)pushTransform(o)}select(objects.length?objects[0]:null);await refreshAssetListing();log('Loaded saved scene layout.','ok');await refreshNativeIds()}catch(error){if(shouldBlockSaveAfterLoadError(error))blockSaving(String(error));else log('No saved scene yet; saving will create it.','ok')}}
loadSavedScene().then(()=>refreshAssetListing());
if(projectQuery.get('template')==='2d')toast('2D starter project selected. 2D renderer integration is not implemented yet.');
if(projectQuery.get('template')==='empty')log('Empty project opened.');

let pointerStart=null;
renderer.domElement.addEventListener('pointerdown',e=>{pointerStart={x:e.clientX,y:e.clientY,button:e.button}});
renderer.domElement.addEventListener('pointerup',e=>{
 const start=pointerStart;pointerStart=null;
 if(!start||!shouldHandleViewportClick({button:start.button,distance:Math.hypot(e.clientX-start.x,e.clientY-start.y),gizmoDragging:gizmo.dragging,gizmoAxis:gizmo.axis}))return;
 const rect=renderer.domElement.getBoundingClientRect();
 const ndc=new THREE.Vector2(((e.clientX-rect.left)/rect.width)*2-1,-((e.clientY-rect.top)/rect.height)*2+1);
 const raycaster=new THREE.Raycaster();raycaster.setFromCamera(ndc,camera);
 const hits=raycaster.intersectObjects(objects,true);
 const target=hits.length?resolveSelectionRoot(hits[0].object,objects):null;
 select(target);
});

function installPanelSplitters(){
 const layout=$('layout'),left=layout.children[0],middle=layout.children[1],right=layout.children[2],bottom=middle.querySelector('.bottom');
 const leftGrip=document.createElement('div');leftGrip.className='splitter col';layout.insertBefore(leftGrip,middle);
 const rightGrip=document.createElement('div');rightGrip.className='splitter col';layout.insertBefore(rightGrip,right);
 layout.style.gridTemplateColumns='225px 5px minmax(300px,1fr) 5px 285px';
 const attach=(grip,side)=>{
  grip.addEventListener('pointerdown',event=>{
   event.preventDefault();grip.setPointerCapture(event.pointerId);
   const startX=event.clientX,startLeft=left.getBoundingClientRect().width,startRight=right.getBoundingClientRect().width;
   const move=e=>{const dx=e.clientX-startX;const l=side==='left'?Math.max(155,Math.min(360,startLeft+dx)):startLeft;const r=side==='right'?Math.max(210,Math.min(420,startRight-dx)):startRight;layout.style.gridTemplateColumns=l+'px 5px minmax(280px,1fr) 5px '+r+'px'};
   const up=()=>{grip.removeEventListener('pointermove',move);grip.removeEventListener('pointerup',up);grip.removeEventListener('pointercancel',up)};
   grip.addEventListener('pointermove',move);grip.addEventListener('pointerup',up);grip.addEventListener('pointercancel',up);
  });
 };
 attach(leftGrip,'left');attach(rightGrip,'right');
 const rowGrip=document.createElement('div');rowGrip.className='splitter row';middle.insertBefore(rowGrip,bottom);
 rowGrip.addEventListener('pointerdown',event=>{
  event.preventDefault();rowGrip.setPointerCapture(event.pointerId);
  const y=event.clientY,start=bottom.getBoundingClientRect().height;
  const move=e=>{bottom.style.height=Math.max(125,Math.min(window.innerHeight*.62,start-(e.clientY-y)))+'px'};
  const up=()=>{rowGrip.removeEventListener('pointermove',move);rowGrip.removeEventListener('pointerup',up);rowGrip.removeEventListener('pointercancel',up)};
  rowGrip.addEventListener('pointermove',move);rowGrip.addEventListener('pointerup',up);rowGrip.addEventListener('pointercancel',up);
 });
}
installPanelSplitters();


// Assistant provider boundary: deliberately local-only. Replace this adapter later;
// do not put model/network behavior in the chat presentation layer.
const assistantProvider = {
 async sendMessage(message) {
  return { text: 'You typed: ' + message };
 }
};
function appendChatMessage(message, role) {
 const row=document.createElement('div');
 row.className='chat-message '+(role==='user'?'user-message':'assistant-message');
 const content=document.createElement('div');content.className='message-content';
 const title=document.createElement('strong');title.textContent=role==='user'?'You':'Omni Assistant';
 const body=document.createElement('p');body.textContent=message;
 const time=document.createElement('span');time.className='message-time';time.textContent='LOCAL PLACEHOLDER';
 content.append(title,body,time);
 if(role!=='user'){const avatar=document.createElement('span');avatar.className='message-avatar';avatar.textContent='✦';row.append(avatar)}
 row.append(content);$('chat-messages').append(row);$('chat-messages').scrollTop=$('chat-messages').scrollHeight;
}
$('chat-form').addEventListener('submit',async event=>{
 event.preventDefault();
 const input=$('chat-input'),message=input.value.trim();
 if(!message)return;
 appendChatMessage(message,'user');input.value='';
 $('chat-send').disabled=true;
 try{const response=await assistantProvider.sendMessage(message);appendChatMessage(response.text,'assistant')}
 catch{appendChatMessage('The local placeholder could not respond.','assistant')}
 finally{$('chat-send').disabled=false;input.focus()}
});
$('chat-input').addEventListener('keydown',event=>{
 if(event.key==='Enter'&&!event.shiftKey){event.preventDefault();$('chat-form').requestSubmit()}
});
document.querySelectorAll('[data-right-tab]').forEach(button=>button.addEventListener('click',()=>{
 const assistant=button.dataset.rightTab==='assistant';
 document.querySelectorAll('[data-right-tab]').forEach(tab=>{const active=tab===button;tab.classList.toggle('active',active);tab.setAttribute('aria-selected',String(active))});
 $('inspector-panel').classList.toggle('hidden',assistant);
 $('assistant-panel').classList.toggle('hidden',!assistant);
 if(assistant)$('chat-input').focus();
}));


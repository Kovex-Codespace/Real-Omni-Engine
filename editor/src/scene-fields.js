// Unknown scene-document fields (written by a newer editor) must survive
// a load -> save round-trip instead of being erased by the whitelist
// rebuild in sceneDocument(). Known fields always win on save.
const KNOWN_TOP = ['format', 'version', 'viewport', 'objects'];
const KNOWN_VIEWPORT = ['cameraPosition', 'orbitTarget', 'gridVisible'];
const KNOWN_OBJECT = ['name', 'type', 'primitiveType', 'position', 'rotation',
  'scale', 'source', 'parent', 'id', 'material'];
const KNOWN_MATERIAL = ['baseColor', 'baseColorTexture'];

function extrasOf(value, known) {
  const extras = {};
  if (!value || typeof value !== 'object' || Array.isArray(value)) return extras;
  for (const [key, field] of Object.entries(value)) {
    if (!known.includes(key)) extras[key] = field;
  }
  return extras;
}

export function collectSceneExtras(data) {
  const objectExtras = new Map();
  const materialExtras = new Map();
  for (const item of Array.isArray(data?.objects) ? data.objects : []) {
    if (item?.id == null) continue;
    objectExtras.set(item.id, extrasOf(item, KNOWN_OBJECT));
    materialExtras.set(item.id, extrasOf(item.material, KNOWN_MATERIAL));
  }
  return {
    top: extrasOf(data, KNOWN_TOP),
    viewport: extrasOf(data?.viewport, KNOWN_VIEWPORT),
    objects: objectExtras,
    materials: materialExtras,
  };
}

export function mergeSceneExtras(document, extras) {
  if (!extras) return document;
  const merged = {
    ...extras.top,
    ...document,
    viewport: {...extras.viewport, ...document.viewport},
    objects: document.objects.map((object) => {
      const material = object.material
        ? {...(extras.materials.get(object.id) || {}), ...object.material}
        : object.material;
      return {...(extras.objects.get(object.id) || {}), ...object, material};
    }),
  };
  return merged;
}

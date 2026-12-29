// Unknown scene-document fields (written by a newer editor) must survive
// a load -> save round-trip instead of being erased by the whitelist
// rebuild in sceneDocument(). Known fields always win on save.
const KNOWN_TOP = ['format', 'version', 'viewport', 'objects'];
const KNOWN_VIEWPORT = ['cameraPosition', 'orbitTarget', 'gridVisible'];
const KNOWN_OBJECT = ['name', 'type', 'primitiveType', 'position', 'rotation',
  'scale', 'source', 'parent', 'id', 'material', 'physics', 'sprite', 'text'];
const KNOWN_MATERIAL = ['baseColor', 'baseColorTexture'];
const KNOWN_PHYSICS = ['static', 'mass', 'restitution', 'friction', 'velocity',
  'useGravity', 'plane2d', 'shape', 'halfExtents', 'radius', 'offset'];
const KNOWN_SPRITE = ['texture', 'size', 'order'];
const KNOWN_TEXT = ['text', 'size', 'order', 'color'];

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
  const physicsExtras = new Map();
  const spriteExtras = new Map();
  const textExtras = new Map();
  for (const item of Array.isArray(data?.objects) ? data.objects : []) {
    if (item?.id == null) continue;
    objectExtras.set(item.id, extrasOf(item, KNOWN_OBJECT));
    materialExtras.set(item.id, extrasOf(item.material, KNOWN_MATERIAL));
    physicsExtras.set(item.id, extrasOf(item.physics, KNOWN_PHYSICS));
    spriteExtras.set(item.id, extrasOf(item.sprite, KNOWN_SPRITE));
    textExtras.set(item.id, extrasOf(item.text, KNOWN_TEXT));
  }
  return {
    top: extrasOf(data, KNOWN_TOP),
    viewport: extrasOf(data?.viewport, KNOWN_VIEWPORT),
    objects: objectExtras,
    materials: materialExtras,
    physics: physicsExtras,
    sprites: spriteExtras,
    texts: textExtras,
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
      const physics = object.physics
        ? {...(extras.physics?.get(object.id) || {}), ...object.physics}
        : object.physics;
      const sprite = object.sprite
        ? {...(extras.sprites?.get(object.id) || {}), ...object.sprite}
        : object.sprite;
      const text = object.text
        ? {...(extras.texts?.get(object.id) || {}), ...object.text}
        : object.text;
      return {...(extras.objects.get(object.id) || {}), ...object, material,
        physics, sprite, text};
    }),
  };
  return merged;
}

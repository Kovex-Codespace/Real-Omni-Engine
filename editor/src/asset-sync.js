// Pure asset-browser helpers for the editor (spec v0.5).
// Kept free of Three.js and DOM access so they can be unit-tested with
// `node --test` (editor/scripts/asset-sync.test.mjs).
//
// An asset entry is {name, format, size, sourcePath} where sourcePath is the
// portable project reference ("Assets/<name>") or null for session-only
// imports in the browser preview.

const MODEL_EXTENSIONS = new Set(['glb', 'gltf', 'fbx']);
const TEXTURE_EXTENSIONS = new Set(['png', 'bmp', 'ppm', 'jpg', 'jpeg']);

export function assetExtension(name) {
  const dot = String(name || '').lastIndexOf('.');
  return dot < 0 ? '' : String(name).slice(dot + 1).toLowerCase();
}

export function classifyAsset(name) {
  const ext = assetExtension(name);
  if (MODEL_EXTENSIONS.has(ext)) return 'model';
  if (TEXTURE_EXTENSIONS.has(ext)) return 'texture';
  return 'other';
}

export function isModelAsset(asset) {
  return classifyAsset(asset?.name) === 'model';
}

export function isTextureAsset(asset) {
  return classifyAsset(asset?.name) === 'texture';
}

// Group for the asset browser: models first, then textures, then the rest.
// Empty groups are omitted, so an empty project stays empty.
export function groupAssets(assets) {
  const groups = [
    { kind: 'model', label: 'Models', items: [] },
    { kind: 'texture', label: 'Textures', items: [] },
    { kind: 'other', label: 'Other', items: [] },
  ];
  for (const asset of assets || []) {
    const kind = classifyAsset(asset?.name);
    groups.find((g) => g.kind === kind).items.push(asset);
  }
  for (const group of groups) {
    group.items.sort((a, b) => String(a.name).localeCompare(String(b.name)));
  }
  return groups.filter((g) => g.items.length > 0);
}

// Drag payload: the portable source reference when the asset lives in the
// project, otherwise the session asset name.
export function assetDragPayload(asset) {
  return asset?.sourcePath || asset?.name || '';
}

export function findDraggedAsset(assets, payload) {
  if (!payload) return null;
  return (
    (assets || []).find((a) => a.sourcePath && a.sourcePath === payload) ||
    (assets || []).find((a) => a.name === payload) ||
    null
  );
}

// Merge a fresh Assets/ listing from the shell with session-only imports:
// project entries win, in-memory roots are kept for already-loaded models.
export function mergeAssetListing(listed, sessionAssets) {
  const bySource = new Map();
  for (const asset of sessionAssets || []) {
    if (asset.sourcePath) bySource.set(asset.sourcePath, asset);
  }
  const merged = [];
  const seen = new Set();
  for (const entry of listed || []) {
    const existing = bySource.get(entry.sourcePath);
    merged.push(existing ? { ...entry, root: existing.root } : { ...entry });
    seen.add(entry.sourcePath);
  }
  for (const asset of sessionAssets || []) {
    if (!asset.sourcePath || !seen.has(asset.sourcePath)) {
      if (!merged.some((a) => a === asset || (a.name === asset.name && !a.sourcePath))) {
        merged.push(asset);
      }
    }
  }
  return merged;
}

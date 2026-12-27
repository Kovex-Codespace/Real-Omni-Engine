// Pure material helpers for the editor (spec v0.5).
// Kept free of Three.js and DOM access so they can be unit-tested with
// `node --test` (editor/scripts/material-sync.test.mjs).
//
// A scene document object may carry:
//   "material": {"baseColor": [r, g, b] or [r, g, b, a],
//                "baseColorTexture": "Assets/<name>" or null}
// The editor has no material editing UI yet, but it must preserve the
// material through load -> save and into the native viewport document
// instead of silently dropping it (GUI is the main way to build).

export function normalizeMaterial(value) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) return null;
  const color = value.baseColor;
  if (!Array.isArray(color) || (color.length !== 3 && color.length !== 4)) return null;
  const rgba = [color[0], color[1], color[2], color.length === 4 ? color[3] : 1];
  if (!rgba.every((c) => typeof c === 'number' && Number.isFinite(c) && c >= 0 && c <= 1)) {
    return null;
  }
  const texture = value.baseColorTexture ?? null;
  if (texture !== null && typeof texture !== 'string') return null;
  return { baseColor: rgba, baseColorTexture: texture || null };
}

// Copy for the saved / native-viewport document; null when absent/invalid.
export function materialForDocument(material) {
  return normalizeMaterial(material);
}

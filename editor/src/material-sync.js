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

// --- Material editing helpers (inspector UI) ---

export function rgbaToHex(rgba) {
  const channel = (v) =>
    Math.round(Math.min(1, Math.max(0, Number(v) || 0)) * 255)
      .toString(16)
      .padStart(2, '0');
  const c = Array.isArray(rgba) ? rgba : [1, 1, 1, 1];
  return `#${channel(c[0])}${channel(c[1])}${channel(c[2])}`;
}

export function hexToRgba(hex, alpha = 1) {
  const match = /^#?([0-9a-f]{6})$/i.exec(String(hex || '').trim());
  if (!match) return null;
  const value = parseInt(match[1], 16);
  const a = Number.isFinite(alpha) ? Math.min(1, Math.max(0, alpha)) : 1;
  return [((value >> 16) & 255) / 255, ((value >> 8) & 255) / 255, (value & 255) / 255, a];
}

export function materialWithColor(material, rgba) {
  const base = normalizeMaterial(material) || { baseColor: [1, 1, 1, 1], baseColorTexture: null };
  return normalizeMaterial({ baseColor: rgba, baseColorTexture: base.baseColorTexture });
}

export function materialWithTexture(material, textureReference) {
  const base = normalizeMaterial(material) || { baseColor: [1, 1, 1, 1], baseColorTexture: null };
  return normalizeMaterial({
    baseColor: base.baseColor,
    baseColorTexture: textureReference || null,
  });
}

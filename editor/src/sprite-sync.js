// Sprite (2D picture) and text helpers for the editor.
//
// The editor keeps sprite/text state in the same shape as the scene
// document ("sprite": {texture, size:[w,h], order} and
// "text": {text, size, order, color:[r,g,b,a]}) so saving is a direct
// copy and loading needs no translation layer. Normalization mirrors the
// native validation in roe_sprite.h / roe_scene_document.cpp: references
// stay inside Assets/, sizes are in (0, 1000], order is a whole number
// within +/-1000000, and text is printable ASCII only for now (Japanese
// text is not supported yet -- the native side rejects it too).
export const MAX_SPRITE_SIZE = 1000;
export const MAX_SPRITE_ORDER = 1000000;
export const MAX_TEXT_LENGTH = 256;
export const SPRITE_EXTENSIONS = [".png", ".jpg", ".jpeg", ".bmp", ".ppm"];

function finiteNumber(value) {
  return typeof value === "number" && Number.isFinite(value);
}

function clampSize(value, fallback) {
  if (!finiteNumber(value)) return fallback;
  return Math.min(MAX_SPRITE_SIZE, Math.max(0.01, value));
}

function clampOrder(value) {
  if (!finiteNumber(value)) return 0;
  const whole = Math.round(value);
  return Math.min(MAX_SPRITE_ORDER, Math.max(-MAX_SPRITE_ORDER, whole));
}

function clampColorChannel(value, fallback) {
  if (!finiteNumber(value)) return fallback;
  return Math.min(1, Math.max(0, value));
}

// A sprite reference must be a portable Assets/ path: no absolute paths,
// no "..", no backslashes, and a supported image extension. Returns an
// error string, or "" when the reference is usable.
export function spriteReferenceError(reference) {
  if (typeof reference !== "string" || reference.trim() === "") {
    return "2D絵の画像を選んでください";
  }
  const ref = reference.trim();
  if (ref.includes("\\") || ref.startsWith("/") || /^[A-Za-z]:/.test(ref)) {
    return "画像は Assets フォルダの中の相対パスで指定してください";
  }
  const parts = ref.split("/");
  if (parts.some((part) => part === "" || part === "." || part === "..")) {
    return "画像は Assets フォルダの中の相対パスで指定してください";
  }
  if (parts[0] !== "Assets" || parts.length < 2) {
    return "画像は Assets フォルダの中にあるものだけ使えます";
  }
  const lower = ref.toLowerCase();
  if (!SPRITE_EXTENSIONS.some((ext) => lower.endsWith(ext))) {
    return "使える画像は PNG / JPG / BMP / PPM です";
  }
  return "";
}

export function isTextureReference(reference) {
  return spriteReferenceError(reference) === "";
}

export function defaultSprite(reference) {
  return { texture: String(reference || "").trim(), size: [2, 2], order: 0 };
}

// Accepts either the document shape ({texture, size:[w,h], order}) or a
// loose editor shape ({texture, width, height, order}); returns the
// document shape, or null when there is no usable sprite.
export function normalizeSprite(value) {
  if (!value || typeof value !== "object" || Array.isArray(value)) return null;
  const texture = typeof value.texture === "string" ? value.texture.trim() : "";
  if (spriteReferenceError(texture) !== "") return null;
  const size = Array.isArray(value.size) ? value.size : [];
  const width = clampSize(finiteNumber(size[0]) ? size[0] : value.width, 2);
  const height = clampSize(finiteNumber(size[1]) ? size[1] : value.height, 2);
  return { texture, size: [width, height], order: clampOrder(value.order) };
}

export function spriteToDocument(sprite) {
  const normalized = normalizeSprite(sprite);
  return normalized ? { ...normalized, size: [...normalized.size] } : null;
}

export function spriteFromDocument(value) {
  return normalizeSprite(value);
}

// Physics defaults matching a sprite: a box the same size as the picture,
// constrained to the 2D plane. The native side re-derives the box from
// the sprite size as well, so editor and runtime agree.
export function spritePhysicsDefaults(sprite) {
  const normalized = normalizeSprite(sprite);
  const width = normalized ? normalized.size[0] : 2;
  const height = normalized ? normalized.size[1] : 2;
  return {
    enabled: true,
    static: false,
    mass: 1,
    restitution: 0,
    friction: 0.6,
    velocity: [0, 0, 0],
    useGravity: true,
    plane2d: true,
    shape: "box",
    halfExtents: [width / 2, height / 2, 0.25],
    radius: 0.5,
    offset: [0, 0, 0],
  };
}

export function textContentError(text) {
  if (typeof text !== "string" || text.length === 0) {
    return "文字を入れてください";
  }
  if (text.length > MAX_TEXT_LENGTH) {
    return "文字は256文字までです";
  }
  for (const ch of text) {
    const code = ch.codePointAt(0);
    if (code < 0x20 || code > 0x7e) {
      return "今は英数字と記号だけ使えます（日本語は未対応）";
    }
  }
  return "";
}

export function defaultText() {
  return { text: "TEXT", size: 1, order: 10, color: [1, 1, 1, 1] };
}

export function normalizeText(value) {
  if (!value || typeof value !== "object" || Array.isArray(value)) return null;
  const text = typeof value.text === "string" ? value.text : "";
  if (textContentError(text) !== "") return null;
  const color = Array.isArray(value.color) ? value.color : [];
  return {
    text,
    size: clampSize(value.size, 1),
    order: clampOrder(value.order),
    color: [
      clampColorChannel(color[0], 1),
      clampColorChannel(color[1], 1),
      clampColorChannel(color[2], 1),
      clampColorChannel(color[3], 1),
    ],
  };
}

export function textToDocument(text) {
  const normalized = normalizeText(text);
  return normalized ? { ...normalized, color: [...normalized.color] } : null;
}

export function textFromDocument(value) {
  return normalizeText(value);
}

// World width of a text label (mirrors TextWorldWidth in the renderer):
// cell 4 wide, glyph height 5, minus the trailing gap.
export function textWorldWidth(text, size) {
  const content = typeof text === "string" ? text : "";
  if (!content || !finiteNumber(size) || size <= 0) return 0;
  return (size * (content.length * 4 - 1)) / 5;
}

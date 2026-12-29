import test from 'node:test';
import assert from 'node:assert/strict';
import {
  DEFAULT_MATERIAL_ROUGHNESS,
  isValidRoughness,
  normalizeMaterial,
  materialForDocument,
  rgbaToHex,
  hexToRgba,
  materialWithColor,
  materialWithTexture,
  materialWithRoughness,
} from '../src/material-sync.js';

test('normalizeMaterial keeps color, texture, roughness, and defaults', () => {
  assert.deepEqual(
    normalizeMaterial({ baseColor: [0.25, 0.5, 0.75], baseColorTexture: 'Assets/checker.ppm' }),
    {
      baseColor: [0.25, 0.5, 0.75, 1],
      baseColorTexture: 'Assets/checker.ppm',
      roughness: DEFAULT_MATERIAL_ROUGHNESS,
    },
  );
  assert.deepEqual(
    normalizeMaterial({
      baseColor: [1, 0.9, 0.8, 0.5],
      baseColorTexture: null,
      roughness: 0.35,
    }),
    { baseColor: [1, 0.9, 0.8, 0.5], baseColorTexture: null, roughness: 0.35 },
  );
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: 0 }).roughness, 0);
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: 1 }).roughness, 1);
});

test('normalizeMaterial rejects malformed materials and out-of-range roughness', () => {
  assert.equal(normalizeMaterial(null), null);
  assert.equal(normalizeMaterial(undefined), null);
  assert.equal(normalizeMaterial('bad'), null);
  assert.equal(normalizeMaterial({ baseColor: [1.5, 0, 0] }), null);
  assert.equal(normalizeMaterial({ baseColor: [0.5, 0.5] }), null);
  assert.equal(normalizeMaterial({ baseColor: [0, 0, 0], baseColorTexture: 123 }), null);
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: -0.01 }), null);
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: 1.01 }), null);
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: Number.NaN }), null);
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: Number.POSITIVE_INFINITY }), null);
  assert.equal(normalizeMaterial({ baseColor: [1, 1, 1], roughness: '0.5' }), null);
});

test('material survives a document round-trip copy including roughness', () => {
  const loaded = normalizeMaterial({
    baseColor: [0.2, 0.4, 0.8, 1],
    baseColorTexture: 'Assets/brick.bmp',
    roughness: 0.42,
  });
  const saved = materialForDocument(loaded);
  assert.deepEqual(saved, loaded);
  saved.baseColor[0] = 9; // mutating the copy must not touch the original
  assert.equal(loaded.baseColor[0], 0.2);
  assert.equal(loaded.roughness, 0.42);
  assert.equal(materialForDocument(null), null);
});

test('material editing helpers convert color, set texture, and validate roughness', () => {
  assert.equal(rgbaToHex([1, 0, 0, 1]), '#ff0000');
  assert.equal(rgbaToHex([0.5, 0.25, 1, 0.5]), '#8040ff');
  assert.deepEqual(hexToRgba('#ff8000', 0.5), [1, 128 / 255, 0, 0.5]);
  assert.equal(hexToRgba('not-a-color'), null);
  const colored = materialWithColor(null, [1, 0, 0, 1]);
  assert.deepEqual(colored, {
    baseColor: [1, 0, 0, 1],
    baseColorTexture: null,
    roughness: DEFAULT_MATERIAL_ROUGHNESS,
  });
  const rough = materialWithRoughness(colored, 0.25);
  assert.deepEqual(rough, {
    baseColor: [1, 0, 0, 1],
    baseColorTexture: null,
    roughness: 0.25,
  });
  const textured = materialWithTexture(rough, 'Assets/checker.png');
  assert.deepEqual(textured, {
    baseColor: [1, 0, 0, 1],
    baseColorTexture: 'Assets/checker.png',
    roughness: 0.25,
  });
  assert.equal(materialWithTexture(textured, null).baseColorTexture, null);
  assert.equal(materialWithColor(rough, [0, 1, 0, 1]).roughness, 0.25);

  assert.equal(isValidRoughness(0), true);
  assert.equal(isValidRoughness(1), true);
  assert.equal(isValidRoughness(-0.1), false);
  assert.equal(isValidRoughness(1.1), false);
  assert.equal(materialWithRoughness(rough, -0.1), null);
  assert.equal(materialWithRoughness(rough, 1.5), null);
  assert.equal(materialWithRoughness(rough, Number.NaN), null);
  assert.equal(materialWithRoughness(rough, 'bad'), null);
});

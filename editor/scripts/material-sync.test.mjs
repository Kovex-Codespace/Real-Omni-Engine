import test from 'node:test';
import assert from 'node:assert/strict';
import { normalizeMaterial, materialForDocument } from '../src/material-sync.js';

test('normalizeMaterial keeps color and texture, defaults alpha', () => {
  assert.deepEqual(
    normalizeMaterial({ baseColor: [0.25, 0.5, 0.75], baseColorTexture: 'Assets/checker.ppm' }),
    { baseColor: [0.25, 0.5, 0.75, 1], baseColorTexture: 'Assets/checker.ppm' },
  );
  assert.deepEqual(
    normalizeMaterial({ baseColor: [1, 0.9, 0.8, 0.5], baseColorTexture: null }),
    { baseColor: [1, 0.9, 0.8, 0.5], baseColorTexture: null },
  );
});

test('normalizeMaterial rejects malformed materials', () => {
  assert.equal(normalizeMaterial(null), null);
  assert.equal(normalizeMaterial(undefined), null);
  assert.equal(normalizeMaterial('bad'), null);
  assert.equal(normalizeMaterial({ baseColor: [1.5, 0, 0] }), null);
  assert.equal(normalizeMaterial({ baseColor: [0.5, 0.5] }), null);
  assert.equal(normalizeMaterial({ baseColor: [0, 0, 0], baseColorTexture: 123 }), null);
});

test('material survives a document round-trip copy', () => {
  const loaded = normalizeMaterial({
    baseColor: [0.2, 0.4, 0.8, 1],
    baseColorTexture: 'Assets/brick.bmp',
  });
  const saved = materialForDocument(loaded);
  assert.deepEqual(saved, loaded);
  saved.baseColor[0] = 9; // mutating the copy must not touch the original
  assert.equal(loaded.baseColor[0], 0.2);
  assert.equal(materialForDocument(null), null);
});

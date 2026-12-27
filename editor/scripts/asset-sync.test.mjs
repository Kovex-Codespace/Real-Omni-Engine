import test from 'node:test';
import assert from 'node:assert/strict';
import {
  classifyAsset,
  groupAssets,
  assetDragPayload,
  findDraggedAsset,
  mergeAssetListing,
} from '../src/asset-sync.js';

test('classifyAsset separates models, textures and other files', () => {
  assert.equal(classifyAsset('hero.glb'), 'model');
  assert.equal(classifyAsset('hero.FBX'), 'model');
  assert.equal(classifyAsset('checker.png'), 'texture');
  assert.equal(classifyAsset('brick.bmp'), 'texture');
  assert.equal(classifyAsset('notes.txt'), 'other');
  assert.equal(classifyAsset('noextension'), 'other');
});

test('groupAssets groups by kind and keeps an empty project empty', () => {
  assert.deepEqual(groupAssets([]), []);
  const groups = groupAssets([
    { name: 'checker.png', sourcePath: 'Assets/checker.png' },
    { name: 'hero.glb', sourcePath: 'Assets/hero.glb' },
    { name: 'readme.txt', sourcePath: 'Assets/readme.txt' },
    { name: 'brick.png', sourcePath: 'Assets/brick.png' },
  ]);
  assert.deepEqual(groups.map((g) => g.label), ['Models', 'Textures', 'Other']);
  assert.deepEqual(groups[1].items.map((a) => a.name), ['brick.png', 'checker.png']);
});

test('drag payload prefers the portable source reference', () => {
  const asset = { name: 'hero.glb', sourcePath: 'Assets/hero.glb' };
  assert.equal(assetDragPayload(asset), 'Assets/hero.glb');
  assert.equal(findDraggedAsset([asset], 'Assets/hero.glb'), asset);
  assert.equal(findDraggedAsset([asset], 'hero.glb'), asset);
  assert.equal(findDraggedAsset([asset], 'Assets/missing.glb'), null);
  assert.equal(findDraggedAsset([asset], ''), null);
});

test('mergeAssetListing keeps loaded roots and session-only imports', () => {
  const root = { marker: true };
  const session = [
    { name: 'hero.glb', sourcePath: 'Assets/hero.glb', root },
    { name: 'loose.glb', sourcePath: null },
  ];
  const listed = [
    { name: 'hero.glb', format: 'GLB', size: 10, sourcePath: 'Assets/hero.glb' },
    { name: 'checker.png', format: 'PNG', size: 5, sourcePath: 'Assets/checker.png' },
  ];
  const merged = mergeAssetListing(listed, session);
  assert.equal(merged.length, 3);
  assert.equal(merged[0].root, root);
  assert.equal(merged[1].name, 'checker.png');
  assert.equal(merged[2].name, 'loose.glb');
});

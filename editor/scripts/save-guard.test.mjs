import test from 'node:test';
import assert from 'node:assert/strict';
import {isMissingSceneError, shouldBlockSaveAfterLoadError, preservedModelAsset} from '../src/save-guard.js';

test('missing scene file (empty template) does not block saving', () => {
  const error = 'NO_SCENE_FILE: no saved scene yet (empty template); saving will create it';
  assert.equal(isMissingSceneError(error), true);
  assert.equal(shouldBlockSaveAfterLoadError(error), false);
});

test('broken or unsupported saved scene blocks saving', () => {
  for (const error of [
    'Saved scene JSON is invalid: expected value',
    'Unsupported saved scene document',
    'Saved scene has no objects array',
    'Could not load scene: Permission denied',
  ]) {
    assert.equal(shouldBlockSaveAfterLoadError(error), true, error);
  }
});

test('failed model reload keeps its source reference', () => {
  const asset = preservedModelAsset('Assets/hero.glb');
  assert.equal(asset.sourcePath, 'Assets/hero.glb');
  assert.equal(asset.name, 'hero.glb');
  assert.equal(asset.format, 'GLB');
  assert.equal(asset.root, null);
});

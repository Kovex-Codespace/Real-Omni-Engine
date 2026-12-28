import assert from 'node:assert/strict';
import {collectSceneExtras, mergeSceneExtras} from '../src/scene-fields.js';

let passed = 0;
function check(name, fn) { fn(); passed += 1; console.log('ok -', name); }

check('unknown fields survive load -> save', () => {
  const loaded = {
    format: 'roe-scene-preview', version: 2, futureTop: {a: 1},
    viewport: {cameraPosition: [1, 2, 3], orbitTarget: [0, 0, 0],
      gridVisible: false, futureViewport: 'keep'},
    objects: [{name: '<img src=x onerror=alert(1)>', id: 7,
      futureObject: 'keep',
      material: {baseColor: [1, 1, 1, 1], futureMaterial: true}}],
  };
  const rebuilt = {
    format: 'roe-scene-preview', version: 2,
    viewport: {cameraPosition: [9, 9, 9], orbitTarget: [0, 0, 0], gridVisible: true},
    objects: [{name: 'Cube', id: 7, material: {baseColor: [1, 0, 0, 1]}}],
  };
  const merged = mergeSceneExtras(rebuilt, collectSceneExtras(loaded));
  assert.deepEqual(merged.futureTop, {a: 1});
  assert.equal(merged.viewport.futureViewport, 'keep');
  assert.deepEqual(merged.viewport.cameraPosition, [9, 9, 9], 'known field wins');
  assert.equal(merged.objects[0].futureObject, 'keep');
  assert.equal(merged.objects[0].material.futureMaterial, true);
  assert.deepEqual(merged.objects[0].material.baseColor, [1, 0, 0, 1]);
});

check('no extras is a no-op', () => {
  const document = {format: 'roe-scene-preview', version: 2,
    viewport: {}, objects: []};
  assert.deepEqual(mergeSceneExtras(document, collectSceneExtras(document)),
    document);
});

console.log(`scene-fields tests passed (${passed})`);

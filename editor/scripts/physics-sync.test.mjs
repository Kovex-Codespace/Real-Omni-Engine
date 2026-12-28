import test from 'node:test';
import assert from 'node:assert/strict';
import {normalizePhysics, physicsForDocument, defaultPhysics, inputMask,
  chooseInputTarget, createPlaySimulation} from '../src/physics-sync.js';
import {collectSceneExtras, mergeSceneExtras} from '../src/scene-fields.js';

const floor = {id: 1, position: [0, -0.5, 0], scale: [1, 1, 1], parent: null,
  physics: normalizePhysics({static: true, halfExtents: [10, 0.5, 10]})};
const player = {id: 2, position: [0, 3, 0], scale: [1, 1, 1], parent: null,
  physics: normalizePhysics({mass: 1, halfExtents: [0.5, 0.5, 0.5]})};

test('physics normalize clamps and defaults', () => {
  assert.equal(normalizePhysics(null), null);
  const p = normalizePhysics({mass: 0, restitution: 9, shape: 'cone'});
  assert.equal(p.mass, 0.001);
  assert.equal(p.restitution, 1);
  assert.equal(p.shape, 'box');
  assert.equal(defaultPhysics('plane').static, true);
  assert.equal(defaultPhysics('sphere').shape, 'sphere');
});

test('input mask follows RoeKey order', () => {
  assert.equal(inputMask(new Set(['w', 'd', ' '])), 1 | 8 | 16);
  assert.equal(inputMask(new Set()), 0);
});

test('input target prefers selected dynamic body', () => {
  const objects = [floor, player];
  assert.equal(chooseInputTarget(objects, 1).id, 2);
  assert.equal(chooseInputTarget(objects, 2).id, 2);
  assert.equal(chooseInputTarget([floor], null), null);
});

test('play falls, input moves and jumps, document untouched', () => {
  const objects = [structuredClone(floor), structuredClone(player)];
  const sim = createPlaySimulation(objects, null);
  assert.equal(sim.targetId, 2);
  for (let i = 0; i < 240; i++) sim.step(1 / 60, new Set());
  let pos = sim.positions().find((p) => p.id === 2).position;
  assert.ok(Math.abs(pos[1] - 0.5) < 0.05, `rest y=${pos[1]}`);
  for (let i = 0; i < 60; i++) sim.step(1 / 60, new Set(['d']));
  pos = sim.positions().find((p) => p.id === 2).position;
  assert.ok(pos[0] > 1, `moved x=${pos[0]}`);
  for (let i = 0; i < 180; i++) sim.step(1 / 60, new Set());
  let highest = 0;
  for (let i = 0; i < 180; i++) {
    sim.step(1 / 60, i === 0 ? new Set([' ']) : new Set());
    highest = Math.max(highest,
      sim.positions().find((p) => p.id === 2).position[1]);
  }
  assert.ok(highest > 1, `jumped y=${highest}`);
  assert.deepEqual(objects[1].position, [0, 3, 0]);
});

test('physics survives document save shape and extras merge', () => {
  const saved = {format: 'roe-scene-preview', version: 3, viewport: {},
    objects: [{id: 2, name: 'Player', physics: {...physicsForDocument(player.physics),
      futureField: 7}}]};
  const extras = collectSceneExtras(saved);
  const document = {format: 'roe-scene-preview', version: 3, viewport: {},
    objects: [{id: 2, name: 'Player',
      physics: physicsForDocument(player.physics)}]};
  const merged = mergeSceneExtras(document, extras);
  assert.equal(merged.objects[0].physics.mass, 1);
  assert.equal(merged.objects[0].physics.futureField, 7);
});

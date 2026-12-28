import test from 'node:test';
import assert from 'node:assert/strict';
import {
  resolveSelectionRoot,
  shouldHandleViewportClick,
  collectSubtreeIds,
  canReparent,
  createCoalescedPusher,
} from '../src/selection-sync.js';

const obj = (id, parentId = null, parent = null) => ({ userData: { id, parentId }, parent });

test('resolveSelectionRoot walks a hit up to its editor object', () => {
  const root = obj(1);
  const child = obj(2, 1, root);
  const leaf = { parent: child };
  assert.equal(resolveSelectionRoot(leaf, [root]), root);
  assert.equal(resolveSelectionRoot(root, [root]), root);
  assert.equal(resolveSelectionRoot({ parent: null }, [root]), null);
  assert.equal(resolveSelectionRoot(null, [root]), null);
});

test('shouldHandleViewportClick ignores drags and gizmo handles', () => {
  const click = { button: 0, distance: 2, gizmoDragging: false, gizmoAxis: null };
  assert.equal(shouldHandleViewportClick(click), true);
  assert.equal(shouldHandleViewportClick({ ...click, distance: 40 }), false);
  assert.equal(shouldHandleViewportClick({ ...click, button: 2 }), false);
  assert.equal(shouldHandleViewportClick({ ...click, gizmoDragging: true }), false);
  assert.equal(shouldHandleViewportClick({ ...click, gizmoAxis: 'X' }), false);
});

test('collectSubtreeIds returns the whole subtree, cycle-safe', () => {
  const objects = [obj(1), obj(2, 1), obj(3, 2), obj(4, 1), obj(5)];
  assert.deepEqual(new Set(collectSubtreeIds(objects, 1)), new Set([1, 2, 3, 4]));
  assert.deepEqual(collectSubtreeIds(objects, 5), [5]);
  const cyclic = [obj(1, 2), obj(2, 1)];
  assert.deepEqual(new Set(collectSubtreeIds(cyclic, 1)), new Set([1, 2]));
});

test('createCoalescedPusher pushes once with the latest value', () => {
  const pushed = [];
  let scheduled = null;
  const timers = {
    setTimeout: (fn) => { scheduled = fn; return 1; },
    clearTimeout: () => { scheduled = null; },
  };
  const pusher = createCoalescedPusher((v) => pushed.push(v), 60, timers);
  pusher.schedule('a');
  pusher.schedule('b');
  assert.equal(pusher.pending, true);
  scheduled();
  assert.deepEqual(pushed, ['b']);
  assert.equal(pusher.pending, false);
  // flush pushes immediately and cancels the trailing timer
  pusher.schedule('c');
  pusher.flush('d');
  assert.deepEqual(pushed, ['b', 'd']);
  assert.equal(scheduled, null);
  // cancel drops the pending push
  pusher.schedule('e');
  pusher.cancel();
  assert.equal(pusher.pending, false);
  assert.deepEqual(pushed, ['b', 'd']);
});

test('canReparent rejects cycles and allows detach', () => {
  const objects = [obj(1), obj(2, 1), obj(3, 2), obj(4)];
  assert.equal(canReparent(objects, 2, null), true);
  assert.equal(canReparent(objects, 2, 4), true);
  assert.equal(canReparent(objects, 2, 2), false);
  assert.equal(canReparent(objects, 1, 3), false);
});

// Pure selection / transform-sync helpers for the editor (spec v0.4 slice 4).
// Kept free of Three.js and DOM access so they can be unit-tested with
// `node --test` (editor/scripts/selection-sync.test.mjs). The editor owns
// the scene objects; these helpers only decide *what* is selected, *whether*
// a viewport click should change the selection, *which* objects a delete
// cascades to, and *when* transform edits are pushed to the native scene.

// Walk from a raycast hit up to the top-level editor object that owns it.
// `objects` is the editor's flat object list; returns null when the hit
// does not belong to any of them (e.g. a gizmo handle or a light).
export function resolveSelectionRoot(hit, objects) {
  const roots = objects instanceof Set ? objects : new Set(objects);
  let target = hit ?? null;
  while (target && !roots.has(target)) target = target.parent ?? null;
  return target ?? null;
}

// A viewport click changes the selection only when it is a plain left
// click that did not turn into an orbit/gizmo drag and did not land on a
// gizmo handle. Clicking a handle without moving must keep the current
// selection instead of raycasting through it and deselecting.
export function shouldHandleViewportClick({ button, distance, gizmoDragging, gizmoAxis }) {
  return button === 0 && distance <= 4 && !gizmoDragging && gizmoAxis == null;
}

// Ids of `rootId` plus every descendant in the editor hierarchy
// (userData.parentId links), cycle-safe. Deleting an object must remove
// the same subtree the native scene destroys recursively, or children
// are left orphaned in the editor pointing at a deleted parent.
export function collectSubtreeIds(objects, rootId) {
  const childrenByParent = new Map();
  for (const object of objects) {
    const parentId = object.userData?.parentId;
    if (parentId == null) continue;
    if (!childrenByParent.has(parentId)) childrenByParent.set(parentId, []);
    childrenByParent.get(parentId).push(object.userData.id);
  }
  const ids = [];
  const seen = new Set();
  const stack = [rootId];
  while (stack.length) {
    const id = stack.pop();
    if (seen.has(id)) continue;
    seen.add(id);
    ids.push(id);
    for (const childId of childrenByParent.get(id) ?? []) stack.push(childId);
  }
  return ids;
}

// Coalesce a burst of transform edits (gizmo drag, inspector typing) into
// one trailing native push, with an explicit flush for drag end / blur so
// the native session always ends up with the final transform.
export function createCoalescedPusher(push, delayMs = 60, timers = { setTimeout, clearTimeout }) {
  let timer = null;
  let pendingValue;
  let hasPending = false;
  const run = () => {
    timer = null;
    if (!hasPending) return;
    const value = pendingValue;
    pendingValue = undefined;
    hasPending = false;
    push(value);
  };
  return {
    schedule(value) {
      pendingValue = value;
      hasPending = true;
      if (timer != null) timers.clearTimeout(timer);
      timer = timers.setTimeout(run, delayMs);
    },
    flush(value) {
      if (value !== undefined) {
        pendingValue = value;
        hasPending = true;
      }
      if (timer != null) timers.clearTimeout(timer);
      run();
    },
    cancel() {
      if (timer != null) timers.clearTimeout(timer);
      timer = null;
      pendingValue = undefined;
      hasPending = false;
    },
    get pending() {
      return hasPending;
    },
  };
}

// A parent change is allowed unless it would create a cycle: the new
// parent must not be the object itself or one of its descendants.
// `null` (detach to the scene root) is always allowed.
export function canReparent(objects, objectId, parentId) {
  if (parentId == null) return true;
  if (parentId === objectId) return false;
  return !collectSubtreeIds(objects, objectId).includes(parentId);
}

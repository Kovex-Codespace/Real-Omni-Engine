// Physics data on scene objects (spec v0.6) plus the browser-preview
// play simulation. In the desktop editor, Play runs the native C++
// PlaySession through Tauri; this JS mirror only covers the browser
// preview (no Tauri), with the same document shape and input rules:
// WASD accelerates the target toward a capped speed, Space jumps from
// rest, stopping discards the simulation so the document is untouched.

const num = (v, fallback) => (Number.isFinite(v) ? v : fallback);
const vec3 = (v, fallback) => Array.isArray(v) && v.length >= 3
  ? [num(v[0], fallback[0]), num(v[1], fallback[1]), num(v[2], fallback[2])]
  : [...fallback];

export function normalizePhysics(value) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) return null;
  return {
    static: value.static === true,
    mass: Math.min(1e6, Math.max(0.001, num(value.mass, 1))),
    restitution: Math.min(1, Math.max(0, num(value.restitution, 0))),
    friction: Math.min(4, Math.max(0, num(value.friction, 0.5))),
    velocity: vec3(value.velocity, [0, 0, 0]),
    useGravity: value.useGravity !== false,
    plane2d: value.plane2d === true,
    shape: value.shape === 'sphere' ? 'sphere' : 'box',
    halfExtents: vec3(value.halfExtents, [0.5, 0.5, 0.5]).map(
      (n) => Math.min(1000, Math.max(0.001, Math.abs(n)))),
    radius: Math.min(1000, Math.max(0.001, Math.abs(num(value.radius, 0.5)))),
    offset: vec3(value.offset, [0, 0, 0]),
  };
}

export function physicsForDocument(value) {
  return normalizePhysics(value);
}

// Sprite physics defaults live in sprite-sync.js (box matches the
// picture, plane2d on); this stays for plain 3D primitives.
export function defaultPhysics(primitiveType) {
  if (primitiveType === 'plane') {
    return normalizePhysics({static: true, shape: 'box',
      halfExtents: [4, 0.05, 4], friction: 0.5});
  }
  if (primitiveType === 'sphere') {
    return normalizePhysics({shape: 'sphere', radius: 0.8, friction: 0.5});
  }
  return normalizePhysics({shape: 'box', halfExtents: [0.75, 0.75, 0.75],
    friction: 0.5});
}

// RoeKey order (W,S,A,D,Space) as a bitmask for the native bridge.
export function inputMask(keys) {
  return (keys.has('w') ? 1 : 0) | (keys.has('s') ? 2 : 0)
    | (keys.has('a') ? 4 : 0) | (keys.has('d') ? 8 : 0)
    | (keys.has(' ') ? 16 : 0);
}

// Input target: the selected dynamic body, else the first dynamic one.
export function chooseInputTarget(objects, selectedId) {
  const dynamic = objects.filter((o) => o.physics && !o.physics.static);
  return dynamic.find((o) => o.id === selectedId) || dynamic[0] || null;
}

function extents(body) {
  return body.physics.shape === 'sphere'
    ? [body.physics.radius, body.physics.radius, body.physics.radius]
    : body.physics.halfExtents;
}

// Browser-preview simulation over document-shaped objects
// ({id, position, scale, parent, physics}). World positions follow the
// parent chain by translation only, matching the native slice.
export function createPlaySimulation(objects, selectedId) {
  const byId = new Map(objects.map((o) => [o.id, o]));
  const worldPos = (o, seen = new Set()) => {
    const p = [...o.position];
    let cur = o;
    while (cur.parent != null && byId.has(cur.parent) && !seen.has(cur.id)) {
      seen.add(cur.id);
      cur = byId.get(cur.parent);
      p[0] += cur.position[0]; p[1] += cur.position[1]; p[2] += cur.position[2];
    }
    return p;
  };
  const bodies = objects.filter((o) => o.physics).map((o) => {
    const plane2d = o.physics.plane2d === true || Boolean(o.sprite);
    const physics = plane2d && o.sprite && o.physics.shape !== 'sphere'
      ? {...o.physics, plane2d: true, halfExtents: [
          o.sprite.size[0] / 2, o.sprite.size[1] / 2,
          Math.max(o.physics.halfExtents[2], 0.05)]}
      : {...o.physics, plane2d};
    const position = worldPos(o);
    return {
      id: o.id, physics, position,
      velocity: plane2d
        ? [o.physics.velocity[0], o.physics.velocity[1], 0]
        : [...o.physics.velocity],
      scale: o.scale || [1, 1, 1],
      plane2d, planeZ: position[2],
    };
  });
  const target = chooseInputTarget(
    bodies.map((b) => ({id: b.id, physics: b.physics})), selectedId);
  let jumpCooldown = 0;
  return {
    targetId: target ? target.id : null,
    bodyCount: bodies.length,
    step(dt, keys) {
      if (!(dt > 0) || dt > 0.25) return false;
      jumpCooldown -= dt;
      const body = bodies.find((b) => b.id === (target && target.id));
      if (body) {
        const wish = [0, 0];
        // 2D target: A/D + Space only; W/S must not move it in depth.
        if (!body.plane2d && keys.has('w')) wish[1] -= 1;
        if (!body.plane2d && keys.has('s')) wish[1] += 1;
        if (keys.has('a')) wish[0] -= 1;
        if (keys.has('d')) wish[0] += 1;
        const len = Math.hypot(wish[0], wish[1]);
        if (len > 0) {
          const cap = 6, maxDelta = 40 * dt;
          body.velocity[0] += Math.max(-maxDelta, Math.min(maxDelta,
            wish[0] / len * cap - body.velocity[0]));
          body.velocity[2] += Math.max(-maxDelta, Math.min(maxDelta,
            wish[1] / len * cap - body.velocity[2]));
        }
        if (keys.has(' ') && jumpCooldown <= 0
            && Math.abs(body.velocity[1]) < 0.5) {
          body.velocity[1] = 5.5;
          jumpCooldown = 0.35;
        }
      }
      const sub = Math.max(1, Math.ceil(dt * 240));
      const h = dt / sub;
      for (let s = 0; s < sub; s++) {
        for (const b of bodies) {
          if (b.physics.static) continue;
          if (b.physics.useGravity) b.velocity[1] -= 9.81 * h;
          if (b.plane2d) b.velocity[2] = 0;
          b.position = b.position.map((p, i) => p + b.velocity[i] * h);
          if (b.plane2d) b.position[2] = b.planeZ;
        }
        for (const a of bodies) {
          if (a.physics.static) continue;
          for (const b of bodies) {
            if (a === b) continue;
            const ea = extents(a).map((e, i) => e * Math.abs(a.scale[i]));
            const eb = extents(b).map((e, i) => e * Math.abs(b.scale[i]));
            const d = a.position.map((p, i) => p - b.position[i]);
            const overlap = ea.map((e, i) => e + eb[i] - Math.abs(d[i]));
            if (overlap.some((o) => o <= 0)) continue;
            const axis = overlap.indexOf(Math.min(...overlap));
            const sign = d[axis] >= 0 ? 1 : -1;
            const share = b.physics.static ? 1
              : (1 / a.physics.mass) / (1 / a.physics.mass + 1 / b.physics.mass);
            a.position[axis] += sign * overlap[axis] * share;
            if (!b.physics.static) b.position[axis] -= sign * overlap[axis] * (1 - share);
            const rest = Math.max(a.physics.restitution, b.physics.restitution);
            const rel = a.velocity[axis] - (b.physics.static ? 0 : b.velocity[axis]);
            if (rel * sign < 0) {
              const bounce = Math.abs(rel) > 1 ? -rel * rest : 0;
              a.velocity[axis] = (b.physics.static ? 0 : b.velocity[axis])
                + sign * bounce;
              const mu = Math.sqrt(a.physics.friction * b.physics.friction);
              for (let i = 0; i < 3; i++) {
                if (i === axis) continue;
                a.velocity[i] *= Math.max(0, 1 - mu * 4 * h);
              }
            }
          }
        }
        for (const b of bodies) {
          if (!b.plane2d) continue;
          b.position[2] = b.planeZ;
          b.velocity[2] = 0;
        }
      }
      return true;
    },
    positions() {
      return bodies.map((b) => {
        const o = byId.get(b.id);
        const parent = o.parent != null ? byId.get(o.parent) : null;
        const base = parent ? worldPos(parent) : [0, 0, 0];
        return {id: b.id, position: b.position.map((p, i) => p - base[i])};
      });
    },
  };
}

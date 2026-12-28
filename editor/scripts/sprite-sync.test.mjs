import test from "node:test";
import assert from "node:assert/strict";
import {
  normalizeSprite, spriteToDocument, spriteFromDocument, defaultSprite,
  spriteReferenceError, spritePhysicsDefaults,
  normalizeText, textToDocument, textFromDocument, defaultText,
  textContentError, textWorldWidth,
} from "../src/sprite-sync.js";
import { normalizePhysics, createPlaySimulation } from "../src/physics-sync.js";
import { collectSceneExtras, mergeSceneExtras } from "../src/scene-fields.js";

test("sprite document shape round-trips", () => {
  const doc = { texture: "Assets/hero.png", size: [2, 1], order: 4 };
  assert.deepEqual(spriteToDocument(spriteFromDocument(doc)), doc);
  assert.deepEqual(defaultSprite("Assets/a.jpg"),
    { texture: "Assets/a.jpg", size: [2, 2], order: 0 });
});

test("sprite references must stay inside Assets with a supported format", () => {
  assert.equal(spriteReferenceError("Assets/hero.PNG"), "");
  assert.equal(spriteReferenceError("Assets/sub/hero.jpeg"), "");
  for (const bad of ["", "../hero.png", "/abs/hero.png", "C:\\hero.png",
    "Assets/../hero.png", "hero.png", "Assets/hero.tga", "Assets/",
    "Other/hero.png"]) {
    assert.notEqual(spriteReferenceError(bad), "", bad);
    assert.equal(normalizeSprite({ texture: bad }), null, bad);
  }
});

test("sprite size and order are clamped to native limits", () => {
  const sprite = normalizeSprite({
    texture: "Assets/a.png", size: [5000, -3], order: 1.6,
  });
  assert.deepEqual(sprite.size, [1000, 0.01]);
  assert.equal(sprite.order, 2);
  assert.equal(normalizeSprite({
    texture: "Assets/a.png", order: 99999999,
  }).order, 1000000);
  assert.equal(normalizeSprite(null), null);
  assert.equal(normalizeSprite("x"), null);
});

test("sprite physics defaults match the picture and constrain to 2D", () => {
  const physics = normalizePhysics(spritePhysicsDefaults(
    { texture: "Assets/a.png", size: [2, 1], order: 0 }));
  assert.equal(physics.plane2d, true);
  assert.deepEqual(physics.halfExtents, [1, 0.5, 0.25]);
  assert.equal(physics.shape, "box");
  assert.equal(physics.useGravity, true);
});

test("text document shape round-trips and validates", () => {
  const doc = { text: "SCORE 100", size: 0.8, order: 10, color: [1, 0.9, 0.2, 1] };
  assert.deepEqual(textToDocument(textFromDocument(doc)), doc);
  assert.equal(defaultText().text, "TEXT");
  assert.equal(textContentError("WIN! 100%"), "");
  assert.notEqual(textContentError(""), "");
  assert.match(textContentError("あ"), /日本語は未対応/);
  assert.equal(normalizeText({ text: "あ" }), null);
  assert.equal(normalizeText({ text: "OK", size: 5000 }).size, 1000);
  assert.deepEqual(normalizeText({ text: "OK", color: [2, -1, 0.5] }).color,
    [1, 0, 0.5, 1]);
  assert.ok(Math.abs(textWorldWidth("WIN", 1) - 11 / 5) < 1e-9);
});

test("unknown sprite/text fields survive load -> save", () => {
  const data = {
    format: "roe-scene-preview", version: 3,
    objects: [{
      id: 1, name: "Hero",
      sprite: { texture: "Assets/a.png", size: [2, 2], order: 1, future: "keep" },
      text: { text: "HI", size: 1, order: 2, color: [1, 1, 1, 1], future: 7 },
      physics: { plane2d: true, future: true },
    }],
  };
  const extras = collectSceneExtras(data);
  const document = {
    format: "roe-scene-preview", version: 3, viewport: {},
    objects: [{
      id: 1, name: "Hero",
      sprite: { texture: "Assets/a.png", size: [3, 3], order: 5 },
      text: { text: "BYE", size: 2, order: 9, color: [1, 0, 0, 1] },
      physics: { plane2d: true },
    }],
  };
  const merged = mergeSceneExtras(document, extras);
  assert.equal(merged.objects[0].sprite.future, "keep");
  assert.deepEqual(merged.objects[0].sprite.size, [3, 3]);
  assert.equal(merged.objects[0].text.future, 7);
  assert.equal(merged.objects[0].text.text, "BYE");
  assert.equal(merged.objects[0].physics.future, true);
});

test("browser play mirror: 2D sprite falls, rests, W does not move depth", () => {
  const objects = [
    {
      id: 1, position: [0, 3, 2], scale: [1, 1, 1], parent: null,
      sprite: { texture: "Assets/hero.png", size: [2, 1], order: 1 },
      physics: normalizePhysics({ velocity: [0, 0, 5], friction: 0.6 }),
    },
    {
      id: 2, position: [0, -0.5, 2], scale: [1, 1, 1], parent: null,
      physics: normalizePhysics({
        static: true, plane2d: true, halfExtents: [10, 0.5, 1],
        friction: 0.6,
      }),
    },
  ];
  const sim = createPlaySimulation(objects, 1);
  for (let i = 0; i < 240; i++) {
    sim.step(1 / 60, i < 30 ? new Set(["w", "d"]) : new Set(["w"]));
  }
  const hero = sim.positions().find((p) => p.id === 1);
  assert.equal(hero.position[2], 2, "Z stays on the 2D plane");
  assert.ok(hero.position[0] > 0.5, "D moves sideways");
  assert.ok(Math.abs(hero.position[1] - 0.5) < 0.1,
    `rests on floor, y=${hero.position[1]}`);
});

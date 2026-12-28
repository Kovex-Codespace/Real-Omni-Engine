#include "roe_physics.h"
#include "roe_play.h"
#include "roe_scene_document.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}
bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

roe::PhysicsBody Floor(float top = 0.0f) {
    roe::PhysicsBody body;
    body.position = {0.0f, top - 0.5f, 0.0f};
    body.rigid.is_static = true;
    body.rigid.friction = 0.5f;
    body.collider.half_extents = {10.0f, 0.5f, 10.0f};
    return body;
}
roe::PhysicsBody Box(roe::Vec3 position, float half = 0.5f) {
    roe::PhysicsBody body;
    body.position = position;
    body.collider.half_extents = {half, half, half};
    return body;
}
void Run(roe::PhysicsWorld& world, int frames, float dt = 1.0f / 60.0f) {
    for (int i = 0; i < frames; ++i) require(world.Step(dt), "step accepted");
}

// Minimum overlap along the SAT axes for two boxes rotated around Z only.
// Used by the test to verify there is really no interpenetration.
float ZBoxOverlap(roe::Vec3 ca, float angle_a, roe::Vec3 ha, roe::Vec3 cb,
                  float angle_b, roe::Vec3 hb) {
    auto axis = [](float angle, int i) -> roe::Vec3 {
        if (i == 0) return {std::cos(angle), std::sin(angle), 0.0f};
        if (i == 1) return {-std::sin(angle), std::cos(angle), 0.0f};
        return {0.0f, 0.0f, 1.0f};
    };
    auto dot = [](roe::Vec3 a, roe::Vec3 b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    };
    auto comp = [](roe::Vec3 v, int i) { return i == 0 ? v.x : (i == 1 ? v.y : v.z); };
    const roe::Vec3 delta{cb.x - ca.x, cb.y - ca.y, cb.z - ca.z};
    float min_overlap = 1e9f;
    for (int side = 0; side < 2; ++side) {
        for (int i = 0; i < 3; ++i) {
            const roe::Vec3 n = side == 0 ? axis(angle_a, i) : axis(angle_b, i);
            float ra = 0.0f;
            float rb = 0.0f;
            for (int k = 0; k < 3; ++k) {
                ra += comp(ha, k) * std::fabs(dot(axis(angle_a, k), n));
                rb += comp(hb, k) * std::fabs(dot(axis(angle_b, k), n));
            }
            const float overlap = ra + rb - std::fabs(dot(delta, n));
            if (overlap < min_overlap) min_overlap = overlap;
        }
    }
    return min_overlap;
}


void plane2d_physics() {
    // Sprite + physics document: falls, rests on the floor, never leaves
    // its Z plane, collider follows the sprite size.
    const std::string json = R"({
      "format":"roe-scene-preview","version":3,
      "objects":[
        {"name":"Hero","type":"2D Sprite","position":[0,3,2],"rotation":[0,0,0],
         "scale":[1,1,1],"id":1,"parent":null,
         "sprite":{"texture":"Assets/hero.png","size":[2,1],"order":1},
         "physics":{"static":false,"mass":1,"restitution":0,"friction":0.6,
                    "velocity":[0,0,5],"useGravity":true,"shape":"box",
                    "halfExtents":[0.1,0.1,0.1],"radius":0.5,"offset":[0,0,0]}},
        {"name":"Floor","type":"Mesh","position":[0,-0.5,2],"rotation":[0,0,0],
         "scale":[1,1,1],"id":2,"parent":null,
         "physics":{"static":true,"mass":1,"restitution":0,"friction":0.6,
                    "velocity":[0,0,0],"useGravity":false,"plane2d":true,
                    "shape":"box","halfExtents":[10,0.5,1],"radius":0.5,
                    "offset":[0,0,0]}}
      ]})";
    auto parsed = roe::ParseSceneDocument(json);
    require(parsed.success, "2D physics document parses");
    roe::PhysicsWorld world;
    std::string error;
    require(roe::BuildPhysicsWorldFromDocument(parsed.document, world, error),
            "2D physics world builds");
    require(world.Bodies().size() == 2, "two 2D bodies");
    const roe::PhysicsBody& hero = world.Bodies()[0];
    require(hero.plane2d, "sprite physics constrained to 2D plane");
    require(std::fabs(hero.collider.half_extents.x - 1.0f) < 1e-5f &&
                std::fabs(hero.collider.half_extents.y - 0.5f) < 1e-5f,
            "collider box follows sprite size");
    require(hero.rigid.velocity.z == 0.0f, "authored Z velocity zeroed");
    for (int i = 0; i < 240; ++i) {
        require(world.Step(1.0f / 60.0f), "2D physics step");
    }
    const roe::PhysicsBody& rested = world.Bodies()[0];
    require(std::fabs(rested.position.y - 0.5f) < 0.05f,
            "sprite rests on floor top");
    require(rested.position.z == 2.0f, "sprite Z stays on its plane");
    require(std::fabs(rested.rigid.velocity.y) < 0.5f, "sprite settles");

    // Box-box in the plane: a falling crate lands on the hero.
    const std::string stacked = R"({
      "format":"roe-scene-preview","version":3,
      "objects":[
        {"name":"Hero","type":"2D Sprite","position":[0,0.5,0],
         "rotation":[0,0,0],"scale":[1,1,1],"id":1,"parent":null,
         "sprite":{"texture":"Assets/hero.png","size":[2,1],"order":1},
         "physics":{"static":true,"mass":1,"restitution":0,"friction":0.6,
                    "velocity":[0,0,0],"useGravity":false,"shape":"box",
                    "halfExtents":[0.1,0.1,0.1],"radius":0.5,"offset":[0,0,0]}},
        {"name":"Crate","type":"2D Sprite","position":[0,4,0],
         "rotation":[0,0,0],"scale":[1,1,1],"id":2,"parent":null,
         "sprite":{"texture":"Assets/crate.png","size":[1,1],"order":2},
         "physics":{"static":false,"mass":1,"restitution":0,"friction":0.6,
                    "velocity":[0,0,0],"useGravity":true,"shape":"box",
                    "halfExtents":[0.1,0.1,0.1],"radius":0.5,"offset":[0,0,0]}}
      ]})";
    auto parsed2 = roe::ParseSceneDocument(stacked);
    require(parsed2.success, "stacked 2D document parses");
    roe::PhysicsWorld world2;
    require(roe::BuildPhysicsWorldFromDocument(parsed2.document, world2, error),
            "stacked 2D world builds");
    for (int i = 0; i < 240; ++i) world2.Step(1.0f / 60.0f);
    require(std::fabs(world2.Bodies()[1].position.y - 1.5f) < 0.05f,
            "crate rests on hero (box-box in plane)");
    require(world2.Bodies()[1].position.z == 0.0f, "crate Z fixed");
}

void plane2d_play_input() {
    const std::string json = R"({
      "format":"roe-scene-preview","version":3,
      "objects":[
        {"name":"Hero","type":"2D Sprite","position":[0,0.5,3],
         "rotation":[0,0,0],"scale":[1,1,1],"id":1,"parent":null,
         "sprite":{"texture":"Assets/hero.png","size":[1,1],"order":1},
         "physics":{"static":false,"mass":1,"restitution":0,"friction":0.6,
                    "velocity":[0,0,0],"useGravity":true,"shape":"box",
                    "halfExtents":[0.5,0.5,0.5],"radius":0.5,"offset":[0,0,0]}},
        {"name":"Floor","type":"Mesh","position":[0,-0.5,3],
         "rotation":[0,0,0],"scale":[1,1,1],"id":2,"parent":null,
         "physics":{"static":true,"mass":1,"restitution":0,"friction":0.6,
                    "velocity":[0,0,0],"useGravity":false,"plane2d":true,
                    "shape":"box","halfExtents":[10,0.5,1],"radius":0.5,
                    "offset":[0,0,0]}}
      ]})";
    auto parsed = roe::ParseSceneDocument(json);
    require(parsed.success, "2D play document parses");
    roe::PlaySession session;
    std::string error;
    require(session.Start(parsed.document, 1, error), "2D play starts");
    roe::PlayInput input;
    input.forward = true; // W must not move a 2D target in depth
    input.right = true;   // D moves it sideways
    for (int i = 0; i < 120; ++i) session.Step(1.0f / 60.0f, input);
    const auto positions = session.Positions();
    require(positions.size() == 2, "2D play positions");
    require(positions[0].local_position.x > 0.5f, "D moves 2D target in X");
    require(positions[0].local_position.z == 3.0f,
            "W does not move 2D target in depth");
    session.Stop();
}

int main() {
    plane2d_physics();
    plane2d_play_input();
    // A box falls under gravity and rests on the floor.
    {
        roe::PhysicsWorld world;
        world.AddBody(Floor());
        const auto box = world.AddBody(Box({0.0f, 3.0f, 0.0f}));
        require(box.has_value(), "box added");
        Run(world, 240);
        const auto& body = world.Bodies()[*box];
        require(near(body.position.y, 0.5f, 0.01f), "box rests on floor");
        require(std::fabs(body.rigid.velocity.y) < 0.1f, "box vertical speed settles");
        require(world.Bodies()[0].position.y == -0.5f, "static floor never moves");
    }
    // A bouncy sphere bounces back up, then settles.
    {
        roe::PhysicsWorld world;
        world.AddBody(Floor());
        roe::PhysicsBody ball;
        ball.position = {0.0f, 3.0f, 0.0f};
        ball.rigid.restitution = 0.8f;
        ball.collider.shape = roe::ColliderShape::Sphere;
        ball.collider.radius = 0.5f;
        const auto index = world.AddBody(ball);
        float highest_after_bounce = 0.0f;
        bool touched = false;
        for (int i = 0; i < 600; ++i) {
            require(world.Step(1.0f / 60.0f), "bounce step");
            const float y = world.Bodies()[*index].position.y;
            require(y > 0.4f, "sphere never sinks through floor");
            if (y < 0.6f) touched = true;
            if (touched) highest_after_bounce = std::max(highest_after_bounce, y);
        }
        require(touched, "sphere reached floor");
        require(highest_after_bounce > 1.2f, "sphere bounced back up");
        require(near(world.Bodies()[*index].position.y, 0.5f, 0.02f),
                "sphere settles on floor");
    }
    // A fast sphere does not tunnel through a thin floor in one frame.
    {
        roe::PhysicsWorld world;
        roe::PhysicsBody thin = Floor();
        thin.position.y = -0.05f;
        thin.collider.half_extents.y = 0.05f;
        world.AddBody(thin);
        roe::PhysicsBody ball;
        ball.position = {0.0f, 2.0f, 0.0f};
        ball.rigid.velocity = {0.0f, -60.0f, 0.0f};
        ball.collider.shape = roe::ColliderShape::Sphere;
        ball.collider.radius = 0.25f;
        const auto index = world.AddBody(ball);
        Run(world, 120);
        require(world.Bodies()[*index].position.y > 0.0f, "fast sphere did not tunnel");
        require(near(world.Bodies()[*index].position.y, 0.25f, 0.02f),
                "fast sphere rests on thin floor");
    }
    // Friction stops a sliding box; a frictionless one keeps sliding.
    {
        roe::PhysicsWorld world;
        world.AddBody(Floor());
        roe::PhysicsBody box = Box({0.0f, 0.5f, 0.0f});
        box.rigid.velocity = {3.0f, 0.0f, 0.0f};
        box.rigid.friction = 0.5f;
        const auto index = world.AddBody(box);
        Run(world, 240);
        require(std::fabs(world.Bodies()[*index].rigid.velocity.x) < 0.05f,
                "friction stops sliding");
        require(world.Bodies()[*index].position.x > 0.5f, "box slid before stopping");
        require(world.Bodies()[*index].position.x < 3.0f, "box did not slide forever");
    }
    // Dynamic bodies push each other; the heavier one moves less.
    {
        roe::PhysicsWorld world;
        world.SetGravity({0.0f, 0.0f, 0.0f});
        roe::PhysicsBody light = Box({-2.0f, 0.0f, 0.0f});
        light.rigid.mass = 1.0f;
        light.rigid.velocity = {4.0f, 0.0f, 0.0f};
        light.rigid.friction = 0.0f;
        roe::PhysicsBody heavy = Box({0.0f, 0.0f, 0.0f});
        heavy.rigid.mass = 10.0f;
        heavy.rigid.friction = 0.0f;
        const auto a = world.AddBody(light);
        const auto b = world.AddBody(heavy);
        Run(world, 120);
        require(world.Bodies()[*b].position.x > 0.05f, "heavy body was pushed");
        require(world.Bodies()[*b].rigid.velocity.x > 0.0f, "heavy body gained speed");
        require(world.Bodies()[*a].position.x < world.Bodies()[*b].position.x - 0.9f,
                "bodies do not overlap after collision");
    }
    // Broken inputs are rejected, never simulated into inf/NaN.
    {
        roe::PhysicsWorld world;
        roe::PhysicsBody bad = Box({0.0f, 1.0f, 0.0f});
        bad.rigid.mass = 0.0f;
        require(!world.AddBody(bad).has_value(), "zero mass rejected");
        bad.rigid.mass = 1e-9f;
        require(!world.AddBody(bad).has_value(), "tiny mass rejected");
        bad.rigid.mass = 1.0f;
        bad.rigid.velocity = {std::numeric_limits<float>::infinity(), 0.0f, 0.0f};
        require(!world.AddBody(bad).has_value(), "infinite velocity rejected");
        bad.rigid.velocity = {};
        bad.collider.half_extents = {0.0f, 0.5f, 0.5f};
        require(!world.AddBody(bad).has_value(), "zero-size collider rejected");
        const auto ok = world.AddBody(Box({0.0f, 1.0f, 0.0f}));
        require(ok.has_value(), "valid body added");
        require(!world.Step(std::numeric_limits<float>::quiet_NaN()), "NaN dt rejected");
        require(!world.Step(0.0f), "zero dt rejected");
        require(!world.Step(10.0f), "huge dt rejected");
        require(!world.ApplyImpulse(*ok, {1e30f, 0.0f, 0.0f}), "huge impulse rejected");
        require(world.ApplyImpulse(*ok, {5.0f, 0.0f, 0.0f}), "normal impulse accepted");
        Run(world, 60);
        const auto& body = world.Bodies()[*ok];
        require(std::isfinite(body.position.x) && std::isfinite(body.rigid.velocity.x),
                "state stays finite");
    }
    // Scene document: physics round-trips, old documents still load.
    {
        const std::string text = R"({
          "format": "roe-scene-preview", "version": 3,
          "objects": [
            {"name": "Floor", "type": "Mesh", "primitiveType": "cube",
             "position": [0, -0.5, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
             "source": null, "parent": null, "id": 1,
             "physics": {"static": true, "shape": "box",
                         "halfExtents": [10, 0.5, 10], "friction": 0.5}},
            {"name": "Ball", "type": "Mesh", "primitiveType": "sphere",
             "position": [0, 3, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
             "source": null, "parent": null, "id": 2,
             "physics": {"static": false, "mass": 2, "restitution": 0.5,
                         "friction": 0.25, "velocity": [1, 0, 0],
                         "useGravity": true, "shape": "sphere", "radius": 0.5,
                         "futureField": 7}},
            {"name": "Decor", "type": "Mesh", "primitiveType": "cube",
             "position": [5, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
             "source": null, "parent": null, "id": 3}
          ]})";
        const auto parsed = roe::ParseSceneDocument(text);
        require(parsed.success, "physics document parses");
        require(parsed.document.objects[0].has_physics, "floor physics read");
        require(parsed.document.objects[0].physics.is_static, "floor is static");
        require(parsed.document.objects[1].physics.shape == "sphere", "ball shape read");
        require(near(parsed.document.objects[1].physics.mass, 2.0f), "ball mass read");
        require(!parsed.document.objects[2].has_physics, "decor has no physics");

        std::string out;
        std::string error;
        require(roe::SerializeSceneDocument(parsed.document, out, error),
                "physics document serializes");
        require(out.find("\"physics\"") != std::string::npos, "physics written");
        require(out.find("futureField") != std::string::npos,
                "unknown physics field preserved");
        const auto reparsed = roe::ParseSceneDocument(out);
        require(reparsed.success, "serialized physics document reparses");
        require(reparsed.document.objects[1].has_physics &&
                    near(reparsed.document.objects[1].physics.restitution, 0.5f) &&
                    near(reparsed.document.objects[1].physics.velocity.x, 1.0f),
                "physics values survive round-trip");

        // Build a world from the document, simulate, write back.
        roe::SceneDocument document = parsed.document;
        roe::PhysicsWorld world;
        require(roe::BuildPhysicsWorldFromDocument(document, world, error),
                "world builds from document");
        require(world.BodyCount() == 2, "only physics objects become bodies");
        Run(world, 360);
        roe::SyncPhysicsWorldToDocument(world, document);
        require(near(document.objects[1].position.y, 0.5f, 0.02f),
                "ball rests on floor after sync back");
        require(document.objects[0].position.y == -0.5f, "static floor unchanged");

        // Broken physics in a document is rejected at load.
        const std::string broken = R"({
          "format": "roe-scene-preview", "version": 3,
          "objects": [{"name": "Bad", "type": "Mesh", "primitiveType": "cube",
            "position": [0, 1, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
            "source": null, "parent": null, "id": 1,
            "physics": {"mass": 0.0000001, "shape": "box"}}]})";
        require(!roe::ParseSceneDocument(broken).success, "tiny mass document rejected");

        // Version 2 document without physics still loads.
        const std::string old = R"({
          "format": "roe-scene-preview", "version": 2,
          "objects": [{"name": "Cube", "type": "Mesh", "primitiveType": "cube",
            "position": [0, 1, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
            "source": null, "parent": null, "id": 1}]})";
        const auto old_parsed = roe::ParseSceneDocument(old);
        require(old_parsed.success, "old document without physics loads");
        require(!old_parsed.document.objects[0].has_physics, "old object has no physics");
    }

    // Play session (slice 2): play falls, input moves/jumps, stop restores.
    {
        const std::string text = R"({
          "format": "roe-scene-preview", "version": 3,
          "objects": [
            {"name": "Floor", "type": "Mesh", "primitiveType": "cube",
             "position": [0, -0.5, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
             "source": null, "parent": null, "id": 1,
             "physics": {"static": true, "shape": "box",
                         "halfExtents": [10, 0.5, 10], "friction": 0.5}},
            {"name": "Player", "type": "Mesh", "primitiveType": "cube",
             "position": [0, 3, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1],
             "source": null, "parent": null, "id": 2,
             "physics": {"static": false, "mass": 1, "friction": 0.5,
                         "shape": "box", "halfExtents": [0.5, 0.5, 0.5]}}
          ]})";
        const auto parsed = roe::ParseSceneDocument(text);
        require(parsed.success, "play document parses");
        roe::SceneDocument document = parsed.document;
        roe::PlaySession session;
        std::string error;
        require(session.Start(document, 0, error), "play starts");
        require(session.IsPlaying() && session.BodyCount() == 2, "play bodies built");
        require(session.InputTargetId() == 2, "first dynamic body is input target");
        for (int i = 0; i < 240; ++i)
            require(session.Step(1.0f / 60.0f, {}), "play step");
        require(near(session.Document().objects[1].position.y, 0.5f, 0.02f),
                "played object fell and rests on floor");
        require(document.objects[1].position.y == 3.0f,
                "editor document untouched during play");
        std::array<bool, 10> keys{};
        keys[3] = true; // D in RoeKey order
        const float start_x = session.Document().objects[1].position.x;
        for (int i = 0; i < 60; ++i)
            require(session.Step(1.0f / 60.0f,
                                 roe::PlayInput::FromKeyStates(keys)),
                    "input step");
        require(session.Document().objects[1].position.x > start_x + 1.0f,
                "D key moved the target +X");
        for (int i = 0; i < 180; ++i)
            require(session.Step(1.0f / 60.0f, {}), "settle step");
        keys = {};
        keys[4] = true; // Space
        float highest = 0.0f;
        for (int i = 0; i < 180; ++i) {
            require(session.Step(1.0f / 60.0f,
                                 roe::PlayInput::FromKeyStates(keys)),
                    "jump step");
            highest = std::max(highest, session.Document().objects[1].position.y);
            keys[4] = false;
        }
        require(highest > 1.0f, "space made the target jump");
        require(near(session.Document().objects[1].position.y, 0.5f, 0.05f),
                "target landed after jump");
        const auto positions = session.Positions();
        require(positions.size() == 2 && positions[1].object_id == 2,
                "positions reported by object id");
        session.Stop();
        require(!session.IsPlaying() && session.BodyCount() == 0, "play stopped");
        require(document.objects[1].position.y == 3.0f &&
                    document.objects[1].position.x == 0.0f,
                "stop restores the original document");
        require(!session.Step(1.0f / 60.0f, {}), "step after stop rejected");
        require(session.Start(document, 2, error), "play restarts");
        require(session.InputTargetId() == 2, "selected target used");
        session.Stop();
    }

    // Rotated colliders: a box rests on a tilted static ramp (OBB vs AABB).
    {
        roe::PhysicsWorld world;
        roe::PhysicsBody ramp = Box({0.0f, 0.0f, 0.0f});
        ramp.rigid.is_static = true;
        ramp.rigid.friction = 1.0f;
        ramp.collider.half_extents = {4.0f, 0.25f, 2.0f};
        ramp.rotation = {0.0f, 0.0f, 0.4f};
        require(world.AddBody(ramp).has_value(), "rotated ramp added");
        roe::PhysicsBody box = Box({0.0f, 2.5f, 0.0f});
        box.rigid.friction = 1.0f;
        const auto index = world.AddBody(box);
        require(index.has_value(), "box on ramp added");
        Run(world, 300);
        const auto& body = world.Bodies()[*index];
        // Plane normal of the ramp top face, rotated +0.4 rad around Z.
        const float s = std::sin(0.4f);
        const float c = std::cos(0.4f);
        const float gap = -s * body.position.x + c * body.position.y;
        // Expected support distance: ramp half thickness 0.25 plus the box
        // projection along the tilted normal 0.5*(s + c) = 0.6551.
        require(std::isfinite(body.position.y), "ramp box position finite");
        require(std::isfinite(gap) && gap > 0.88f && gap < 1.02f,
                "box rests on the rotated ramp surface");
        require(std::fabs(body.rigid.velocity.y) < 0.15f,
                "box vertical speed settles on ramp");
        require(world.Bodies()[0].rotation.z == 0.4f, "static ramp rotation unchanged");
        std::cout << "ramp box gap=" << gap << " y=" << body.position.y
                  << " vy=" << body.rigid.velocity.y << '\n';
    }
    // Rotated box vs axis-aligned floor: a 45-degree cube rests on its edge.
    {
        roe::PhysicsWorld world;
        world.AddBody(Floor());
        roe::PhysicsBody tilted = Box({0.0f, 2.0f, 0.0f});
        tilted.rotation = {0.0f, 0.0f, 0.785398f};
        tilted.rigid.friction = 1.0f;
        const auto index = world.AddBody(tilted);
        require(index.has_value(), "tilted box added");
        Run(world, 300);
        const auto& body = world.Bodies()[*index];
        const float expected = 0.5f * std::sqrt(2.0f); // corner support height
        require(near(body.position.y, expected, 0.02f),
                "45-degree box rests on its corner, not its flat face");
        std::cout << "tilted box rest y=" << body.position.y << " expected="
                  << expected << '\n';
    }
    // Rotated box vs sphere: a sphere falls onto the slanted top of a long box.
    {
        roe::PhysicsWorld world;
        roe::PhysicsBody slab = Box({0.0f, 0.0f, 0.0f});
        slab.rigid.is_static = true;
        slab.rigid.friction = 1.0f;
        slab.collider.half_extents = {2.0f, 0.25f, 2.0f};
        slab.rotation = {0.0f, 0.0f, 0.4f};
        require(world.AddBody(slab).has_value(), "rotated slab added");
        roe::PhysicsBody ball;
        ball.position = {0.0f, 2.0f, 0.0f};
        ball.rigid.friction = 1.0f;
        ball.collider.shape = roe::ColliderShape::Sphere;
        ball.collider.radius = 0.4f;
        const auto index = world.AddBody(ball);
        require(index.has_value(), "sphere on slab added");
        Run(world, 300);
        const auto& body = world.Bodies()[*index];
        const float s = std::sin(0.4f);
        const float c = std::cos(0.4f);
        const float gap = -s * body.position.x + c * body.position.y;
        // Contact distance along the tilted normal: 0.25 + 0.4 = 0.65.
        require(std::isfinite(gap) && gap > 0.62f && gap < 0.72f,
                "sphere rests on the rotated box face");
        std::cout << "sphere on rotated box gap=" << gap << " y="
                  << body.position.y << '\n';
    }
    // Rotated box vs rotated box: both 45-degree cubes must not interpenetrate.
    {
        roe::PhysicsWorld world;
        world.SetGravity({0.0f, 0.0f, 0.0f});
        roe::PhysicsBody a = Box({-2.0f, 0.0f, 0.0f});
        a.rotation = {0.0f, 0.0f, 0.785398f};
        a.rigid.velocity = {6.0f, 0.0f, 0.0f};
        a.rigid.friction = 0.0f;
        roe::PhysicsBody b = Box({2.0f, 0.0f, 0.0f});
        b.rotation = {0.0f, 0.0f, -0.785398f};
        b.rigid.friction = 0.0f;
        const auto ia = world.AddBody(a);
        const auto ib = world.AddBody(b);
        require(ia.has_value() && ib.has_value(), "rotated boxes added");
        float max_overlap = -1.0e9f;
        for (int frame = 0; frame < 120; ++frame) {
            require(world.Step(1.0f / 60.0f), "rotated box step");
            const auto& cur_a = world.Bodies()[*ia];
            const auto& cur_b = world.Bodies()[*ib];
            const float overlap = ZBoxOverlap(
                cur_a.position, cur_a.rotation.z, cur_a.collider.half_extents,
                cur_b.position, cur_b.rotation.z, cur_b.collider.half_extents);
            if (overlap > max_overlap) max_overlap = overlap;
        }
        const auto& ba = world.Bodies()[*ia];
        const auto& bb = world.Bodies()[*ib];
        const float overlap = ZBoxOverlap(
            ba.position, ba.rotation.z, ba.collider.half_extents, bb.position,
            bb.rotation.z, bb.collider.half_extents);
        require(std::isfinite(max_overlap) && max_overlap <= 0.02f,
                "rotated boxes never interpenetrate during the collision");
        require(std::isfinite(overlap) && overlap <= 0.02f,
                "rotated boxes do not overlap after collision");
        std::cout << "rotated boxes max overlap=" << max_overlap
                  << " final overlap=" << overlap << '\n';
        require(std::fabs(bb.position.x - 2.0f) + std::fabs(bb.position.y) > 0.05f,
                "collision pushed the second rotated box");
        require(std::fabs(ba.rotation.z - 0.785398f) < 1e-5f &&
                    std::fabs(bb.rotation.z + 0.785398f) < 1e-5f,
                "collision does not alter fixed orientations");
    }
    // Broken rotation values are rejected; large valid angles stay finite.
    {
        roe::PhysicsWorld world;
        roe::PhysicsBody bad = Box({0.0f, 1.0f, 0.0f});
        bad.rotation = {std::numeric_limits<float>::infinity(), 0.0f, 0.0f};
        require(!world.AddBody(bad).has_value(), "infinite rotation rejected");
        bad.rotation = {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};
        require(!world.AddBody(bad).has_value(), "NaN rotation rejected");
        bad.rotation = {1.0e30f, 0.0f, 0.0f};
        require(!world.AddBody(bad).has_value(), "huge rotation rejected");
        bad.rotation = {roe::kMaxRotation + 1.0f, 0.0f, 0.0f};
        require(!world.AddBody(bad).has_value(), "rotation over bound rejected");

        roe::PhysicsBody extreme = Box({0.0f, 3.0f, 0.0f});
        extreme.rotation = {roe::kMaxRotation - 1.0f, -roe::kMaxRotation + 1.0f,
                            roe::kMaxRotation - 1.0f};
        const auto ok = world.AddBody(extreme);
        require(ok.has_value(), "large but bounded rotation accepted");
        world.AddBody(Floor());
        require(world.SetVelocity(*ok, {1000.0f, 0.0f, 0.0f}),
                "max-speed velocity accepted");
        Run(world, 120);
        const auto& body = world.Bodies()[*ok];
        require(std::isfinite(body.position.x) && std::isfinite(body.position.y) &&
                    std::isfinite(body.position.z) &&
                    std::isfinite(body.rigid.velocity.x) &&
                    std::isfinite(body.rigid.velocity.y) &&
                    std::isfinite(body.rigid.velocity.z),
                "large rotation plus max speed stays finite");
    }
    // Scene document rotation drives collider orientation, and bad rotation fails.
    {
        const std::string text = R"({
          "format": "roe-scene-preview", "version": 3,
          "objects": [
            {"name": "Ramp", "type": "Mesh", "primitiveType": "cube",
             "position": [0, 0, 0], "rotation": [0, 0, 0.4], "scale": [1, 1, 1],
             "source": null, "parent": null, "id": 1,
             "physics": {"static": true, "shape": "box",
                         "halfExtents": [4, 0.25, 2]}}
          ]})";
        const auto parsed = roe::ParseSceneDocument(text);
        require(parsed.success, "rotated physics document parses");
        roe::PhysicsWorld world;
        std::string error;
        require(roe::BuildPhysicsWorldFromDocument(parsed.document, world, error),
                "world builds with rotated body");
        require(world.BodyCount() == 1 && near(world.Bodies()[0].rotation.z, 0.4f),
                "document rotation copied into collider body");

        roe::SceneDocument huge = parsed.document;
        huge.objects[0].rotation_radians = {0.0f, 0.0f, 1.0e30f};
        require(!roe::BuildPhysicsWorldFromDocument(huge, world, error),
                "huge document rotation rejected by physics build");
    }

    std::cout << "physics tests passed\n";
    return 0;
}

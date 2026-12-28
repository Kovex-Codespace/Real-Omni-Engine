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

int main() {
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

    std::cout << "physics tests passed\n";
    return 0;
}

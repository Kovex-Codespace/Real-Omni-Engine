// Omni Script host: the object table and event dispatch that generated
// C++ talks to. See roe_omni.h for the contract and docs/OMNI_SCRIPT.md
// for the grammar. The engine adapter syncs scene objects into this
// table (AddObject / SetPosition) and reads results back (TextOf,
// FindObject); scripts never touch scene or physics internals directly.
#include "roe_omni.h"

#include <algorithm>
#include <cmath>

namespace roe::omni {
namespace {

// Position of a script value: an object reference reads the host table,
// a `values of x = ..., y = ..., z = ...` value reads its own fields
// (that is what `position of X` returns, so distance/move accept it).
bool ReadPosition(const Host& host, const Value& value, double& x, double& y,
                  double& z) {
    if (value.GetKind() == Value::Kind::Object) {
        const HostObject* object = host.FindObject(value.AsString());
        if (!object) return false;
        x = object->x;
        y = object->y;
        z = object->z;
        return true;
    }
    if (value.GetKind() == Value::Kind::Values) {
        const auto& fields = value.Fields();
        auto read = [&fields](const char* name) {
            auto it = fields.find(name);
            return it == fields.end() ? 0.0 : it->second.AsNumber();
        };
        x = read("x");
        y = read("y");
        z = read("z");
        return true;
    }
    return false;
}

} // namespace

void Host::AddObject(const std::string& name, double x, double y, double z,
                     const std::string& group) {
    if (HostObject* object = FindObject(name)) {
        // Re-adding an existing name is the adapter's per-frame sync:
        // update position and group, keep everything the script or the
        // adapter set meanwhile (text, fields, facing, visible, and a
        // deleted mark, so syncing cannot resurrect a deleted object).
        object->x = x;
        object->y = y;
        object->z = z;
        object->group = group;
        return;
    }
    HostObject object;
    object.name = name;
    object.x = x;
    object.y = y;
    object.z = z;
    object.group = group;
    objects_.push_back(std::move(object));
}

HostObject* Host::FindObject(const std::string& name) {
    for (auto& object : objects_)
        if (object.name == name) return &object;
    return nullptr;
}

const HostObject* Host::FindObject(const std::string& name) const {
    for (const auto& object : objects_)
        if (object.name == name) return &object;
    return nullptr;
}

void Host::SetPosition(const std::string& name, double x, double y, double z) {
    HostObject* object = FindObject(name);
    if (!object) {
        AddObject(name, x, y, z);
        return;
    }
    object->x = x;
    object->y = y;
    object->z = z;
}

void Host::SetText(const std::string& name, const std::string& text) {
    HostObject* object = FindObject(name);
    if (!object) {
        AddObject(name, 0, 0, 0);
        object = FindObject(name);
    }
    object->text = text;
    object->fields["text"] = Value(text);
}

std::string Host::TextOf(const std::string& name) const {
    const HostObject* object = FindObject(name);
    return object ? object->text : "";
}

void Host::Attach(const std::string& owner, std::shared_ptr<Script> script) {
    if (!script) return;
    script->host_ = this;
    script->owner_ = owner;
    bool already_attached =
        std::find(scripts_.begin(), scripts_.end(), script) != scripts_.end();
    if (already_attached) return;
    scripts_.push_back(script);
    script->Init();
    // Attached after Start (for example an object created mid-play):
    // its start event still fires once, right away.
    if (started_) script->OnStart();
}

void Host::Start() {
    if (started_) return;
    started_ = true;
    // Copy: an OnStart handler may attach another script.
    auto scripts = scripts_;
    for (auto& script : scripts) script->OnStart();
}

void Host::Update(double dt, const KeyState& keys) {
    dt_ = dt;
    keys_ = keys;
    auto scripts = scripts_;
    for (auto& script : scripts) script->OnUpdate();

    // Hit/leave transitions. Approximation for this slice: an object
    // touches another when their centres are closer than 1.2m. Real
    // physics contact reporting is a later slice (docs say so too).
    // Snapshot who touches whom first, so a handler that moves or
    // deletes objects cannot change this frame's other transitions.
    std::vector<std::string> owners;
    for (const auto& script : scripts_)
        if (std::find(owners.begin(), owners.end(), script->owner_) ==
            owners.end())
            owners.push_back(script->owner_);

    std::set<std::pair<std::string, std::string>> now_touching;
    for (const auto& owner : owners) {
        const HostObject* self = FindObject(owner);
        if (!self || self->deleted) continue;
        for (const auto& other : objects_) {
            if (other.name == owner || other.deleted) continue;
            double dx = other.x - self->x;
            double dy = other.y - self->y;
            double dz = other.z - self->z;
            if (std::sqrt(dx * dx + dy * dy + dz * dz) < 1.2)
                now_touching.insert({owner, other.name});
        }
    }

    // Fire in a stable order: owners in attach order, others in the
    // order they were added. Pairs that were touching but whose other
    // object is gone from the table cannot occur (objects are marked
    // deleted, never removed), so one pass over the table covers both
    // new touches and ended ones.
    for (const auto& owner : owners) {
        for (const auto& other : objects_) {
            if (other.name == owner) continue;
            auto pair = std::make_pair(owner, other.name);
            bool was = touching_.count(pair) != 0;
            bool now = now_touching.count(pair) != 0;
            if (was == now) continue;
            for (auto& script : scripts) {
                if (script->owner_ != owner) continue;
                if (now)
                    script->OnHit(Value::Object(other.name));
                else
                    script->OnLeave(Value::Object(other.name));
            }
        }
    }
    touching_ = std::move(now_touching);
}

Value Host::Find(const std::string& name) {
    const HostObject* object = FindObject(name);
    if (!object || object->deleted) return Value();
    return Value::Object(name);
}

Value Host::Group(const std::string& group) {
    std::vector<Value> members;
    for (const auto& object : objects_)
        if (!object.deleted && object.group == group)
            members.push_back(Value::Object(object.name));
    return Value::List(std::move(members));
}

Value Host::Parent(const std::string& owner) {
    const HostObject* object = FindObject(owner);
    if (!object || object->parent.empty()) return Value();
    const HostObject* parent = FindObject(object->parent);
    if (!parent || parent->deleted) return Value();
    return Value::Object(object->parent);
}

Value Host::Children(const std::string& owner) {
    std::vector<Value> children;
    for (const auto& object : objects_)
        if (!object.deleted && object.parent == owner)
            children.push_back(Value::Object(object.name));
    return Value::List(std::move(children));
}

Value Host::GetField(const Value& object, const std::string& field) {
    if (object.GetKind() == Value::Kind::Values) {
        const auto& fields = object.Fields();
        auto it = fields.find(field);
        return it == fields.end() ? Value() : it->second;
    }
    if (object.GetKind() != Value::Kind::Object) return Value();
    const HostObject* host_object = FindObject(object.AsString());
    if (!host_object) return Value();
    if (field == "text") return Value(host_object->text);
    if (field == "visible") return Value(host_object->visible);
    auto it = host_object->fields.find(field);
    return it == host_object->fields.end() ? Value() : it->second;
}

void Host::SetField(const Value& object, const std::string& field,
                    const Value& value) {
    if (object.GetKind() == Value::Kind::Values) {
        // Values share their field map, so writing through a copy
        // writes the value the script holds.
        Value copy = object;
        copy.Fields()[field] = value;
        return;
    }
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) {
        // A script writing Game.score before the adapter added Game
        // still gets a table entry to hold the value.
        AddObject(object.AsString(), 0, 0, 0);
        host_object = FindObject(object.AsString());
    }
    if (field == "text") {
        host_object->text = ToString(value);
        host_object->fields["text"] = Value(host_object->text);
        return;
    }
    if (field == "visible") host_object->visible = Truthy(value);
    host_object->fields[field] = value;
}

Value Host::Position(const Value& object) {
    double x = 0, y = 0, z = 0;
    ReadPosition(*this, object, x, y, z);
    return Value::Values(
        {{"x", Value(x)}, {"y", Value(y)}, {"z", Value(z)}});
}

Value Host::Distance(const Value& a, const Value& b) {
    double ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;
    ReadPosition(*this, a, ax, ay, az);
    ReadPosition(*this, b, bx, by, bz);
    double dx = bx - ax, dy = by - ay, dz = bz - az;
    return Value(std::sqrt(dx * dx + dy * dy + dz * dz));
}

void Host::MoveTo(const Value& object, const Value& x, const Value& y,
                  const Value& z) {
    if (object.GetKind() != Value::Kind::Object) return;
    SetPosition(object.AsString(), x.AsNumber(), y.AsNumber(), z.AsNumber());
}

void Host::MoveBy(const Value& object, double dx, double dy, double dz) {
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) {
        AddObject(object.AsString(), 0, 0, 0);
        host_object = FindObject(object.AsString());
    }
    host_object->x += dx;
    host_object->y += dy;
    host_object->z += dz;
}

void Host::Turn(const Value& object, const Value& degrees) {
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) {
        AddObject(object.AsString(), 0, 0, 0);
        host_object = FindObject(object.AsString());
    }
    // Positive degrees turn left seen from above (yaw about +Y):
    // facing -Z turned by 90 degrees faces -X.
    double radians = degrees.AsNumber() * 3.14159265358979323846 / 180.0;
    double cos_turn = std::cos(radians);
    double sin_turn = std::sin(radians);
    double facing_x = host_object->facing_x;
    double facing_z = host_object->facing_z;
    host_object->facing_x = facing_x * cos_turn + facing_z * sin_turn;
    host_object->facing_z = -facing_x * sin_turn + facing_z * cos_turn;
}

void Host::Push(const Value& object, const Value& amount) {
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) {
        AddObject(object.AsString(), 0, 0, 0);
        host_object = FindObject(object.AsString());
    }
    // Kinematic nudge along facing on the host table. Where physics
    // runs (the pin-push proof game), physics stays authoritative for
    // the real body; the adapter's per-frame sync overwrites this.
    double length = std::sqrt(host_object->facing_x * host_object->facing_x +
                              host_object->facing_z * host_object->facing_z);
    if (length == 0) return;
    double step = amount.AsNumber() / length;
    host_object->x += host_object->facing_x * step;
    host_object->z += host_object->facing_z * step;
}

void Host::SetVisible(const Value& object, bool visible) {
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) {
        AddObject(object.AsString(), 0, 0, 0);
        host_object = FindObject(object.AsString());
    }
    host_object->visible = visible;
}

void Host::PlayAnimation(const Value& object, const std::string& name) {
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) {
        AddObject(object.AsString(), 0, 0, 0);
        host_object = FindObject(object.AsString());
    }
    host_object->animation = name;
}

void Host::Send(const std::string& event, const Value& value) {
    // Collect handlers first: a handler may attach a script or send
    // another event, and neither may disturb this dispatch.
    std::vector<std::function<void(Value)>> handlers;
    for (const auto& script : scripts_) {
        auto it = script->events_.find(event);
        if (it != script->events_.end()) handlers.push_back(it->second);
    }
    for (auto& handler : handlers) handler(value);
}

void Host::Create(const std::string& kind, const Value& at) {
    double x = 0, y = 0, z = 0;
    ReadPosition(*this, at, x, y, z);
    std::string name = kind;
    for (int suffix = 2; FindObject(name); ++suffix)
        name = kind + std::to_string(suffix);
    AddObject(name, x, y, z);
}

void Host::Delete(const Value& object) {
    if (object.GetKind() != Value::Kind::Object) return;
    HostObject* host_object = FindObject(object.AsString());
    if (!host_object) return;
    host_object->deleted = true;
    host_object->visible = false;
}

void Host::Expose(const std::string& owner, const std::string& name,
                  Value* slot) {
    // Owner-qualified so two scripts showing `speed` do not collide;
    // the editor binding reads "Game.speed" style keys.
    exposed_[owner.empty() ? name : owner + "." + name] = slot;
}

void Host::RegisterKind(const std::string& kind, const std::string& parent) {
    kinds_[kind] = parent;
}


void Host::PlaySound(const Value& reference, int line) {
    if (reference.GetKind() != Value::Kind::String)
        Fail(line, "play sound needs a file name like \"hit.wav\"");
    if (!sound_player_) return; // silent: no audio wired in this host
    std::string error;
    if (!sound_player_(reference.AsString(), error))
        Fail(line, error.empty() ? "could not play sound " +
                                       reference.AsString()
                                 : error);
}

} // namespace roe::omni

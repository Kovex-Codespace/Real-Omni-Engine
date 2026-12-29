#pragma once
// Omni Script runtime (v0.7 minimal slice).
//
// Omni Script is transpiled to C++ (see docs/OMNI_SCRIPT.md). The
// generated C++ talks to the engine through this header: every script
// value is a roe::omni::Value, and every engine effect (moving an
// object, changing text, logging, key input, events) goes through
// roe::omni::Host. The host owns a small object table that the engine
// adapter syncs from the scene document each frame; that keeps the
// scripting module independent of scene/physics internals.
//
// Errors carry the original .omni line number, never a generated line.
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace roe::omni {

struct OmniError : std::runtime_error {
    int line = 0;
    OmniError(int line_, const std::string& message)
        : std::runtime_error(message), line(line_) {}
};

class Value {
public:
    enum class Kind { Nothing, Bool, Number, String, List, Values, Object };

    Value() = default;
    Value(bool v) : kind_(Kind::Bool), bool_(v) {}
    Value(double v) : kind_(Kind::Number), number_(v) {}
    Value(int v) : kind_(Kind::Number), number_(v) {}
    Value(const char* v) : kind_(Kind::String), string_(v) {}
    Value(std::string v) : kind_(Kind::String), string_(std::move(v)) {}

    static Value List(std::vector<Value> items) {
        Value v;
        v.kind_ = Kind::List;
        v.list_ = std::make_shared<std::vector<Value>>(std::move(items));
        return v;
    }
    static Value Values(std::map<std::string, Value> fields) {
        Value v;
        v.kind_ = Kind::Values;
        v.fields_ =
            std::make_shared<std::map<std::string, Value>>(std::move(fields));
        return v;
    }
    static Value Object(std::string name) {
        Value v;
        v.kind_ = Kind::Object;
        v.string_ = std::move(name);
        return v;
    }

    Kind GetKind() const { return kind_; }
    bool IsNothing() const { return kind_ == Kind::Nothing; }
    bool AsBool() const { return kind_ == Kind::Bool && bool_; }
    double AsNumber() const {
        return kind_ == Kind::Number ? number_ : 0.0;
    }
    const std::string& AsString() const { return string_; }
    std::vector<Value>& Items() {
        if (!list_) list_ = std::make_shared<std::vector<Value>>();
        return *list_;
    }
    const std::vector<Value>& Items() const {
        static const std::vector<Value> empty;
        return list_ ? *list_ : empty;
    }
    std::map<std::string, Value>& Fields() {
        if (!fields_) fields_ = std::make_shared<std::map<std::string, Value>>();
        return *fields_;
    }
    const std::map<std::string, Value>& Fields() const {
        static const std::map<std::string, Value> empty;
        return fields_ ? *fields_ : empty;
    }

private:
    Kind kind_ = Kind::Nothing;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::shared_ptr<std::vector<Value>> list_;
    std::shared_ptr<std::map<std::string, Value>> fields_;
};

inline bool Truthy(const Value& v) {
    switch (v.GetKind()) {
        case Value::Kind::Nothing: return false;
        case Value::Kind::Bool: return v.AsBool();
        case Value::Kind::Number: return v.AsNumber() != 0.0;
        case Value::Kind::String: return !v.AsString().empty();
        default: return true;
    }
}

inline std::string ToString(const Value& v) {
    switch (v.GetKind()) {
        case Value::Kind::Nothing: return "nothing";
        case Value::Kind::Bool: return v.AsBool() ? "true" : "false";
        case Value::Kind::Number: {
            double n = v.AsNumber();
            if (n == std::floor(n) && std::abs(n) < 1e15)
                return std::to_string(static_cast<long long>(n));
            std::string s = std::to_string(n);
            while (!s.empty() && s.back() == '0') s.pop_back();
            if (!s.empty() && s.back() == '.') s.pop_back();
            return s;
        }
        case Value::Kind::String:
        case Value::Kind::Object: return v.AsString();
        case Value::Kind::List: return "list";
        case Value::Kind::Values: return "values";
    }
    return "";
}

inline Value StrCat(std::vector<Value> parts) {
    std::string out;
    for (const auto& p : parts) out += ToString(p);
    return Value(out);
}

[[noreturn]] inline void Fail(int line, const std::string& message) {
    throw OmniError(line, message);
}

inline double NeedNumber(const Value& v, int line, const char* what) {
    if (v.GetKind() != Value::Kind::Number)
        Fail(line, std::string(what) + " needs a number, got " +
                       ToString(v));
    return v.AsNumber();
}

inline Value Add(const Value& a, const Value& b, int line) {
    if (a.GetKind() == Value::Kind::String ||
        b.GetKind() == Value::Kind::String)
        return Value(ToString(a) + ToString(b));
    return Value(NeedNumber(a, line, "add") + NeedNumber(b, line, "add"));
}
inline Value Sub(const Value& a, const Value& b, int line) {
    return Value(NeedNumber(a, line, "subtract") -
                 NeedNumber(b, line, "subtract"));
}
inline Value Mul(const Value& a, const Value& b, int line) {
    return Value(NeedNumber(a, line, "multiply") *
                 NeedNumber(b, line, "multiply"));
}
inline Value Div(const Value& a, const Value& b, int line) {
    double d = NeedNumber(b, line, "divide");
    if (d == 0.0) Fail(line, "division by zero");
    return Value(NeedNumber(a, line, "divide") / d);
}
inline Value Remainder(const Value& a, const Value& b, int line) {
    double d = NeedNumber(b, line, "remainder");
    if (d == 0.0) Fail(line, "remainder by zero (division by zero)");
    return Value(std::fmod(NeedNumber(a, line, "remainder"), d));
}
inline Value Neg(const Value& a, int line) {
    return Value(-NeedNumber(a, line, "negate"));
}
inline bool Equal(const Value& a, const Value& b) {
    if (a.GetKind() != b.GetKind()) return false;
    switch (a.GetKind()) {
        case Value::Kind::Nothing: return true;
        case Value::Kind::Bool: return a.AsBool() == b.AsBool();
        case Value::Kind::Number: return a.AsNumber() == b.AsNumber();
        case Value::Kind::String:
        case Value::Kind::Object: return a.AsString() == b.AsString();
        default: return false;
    }
}
inline bool Less(const Value& a, const Value& b, int line) {
    return NeedNumber(a, line, "compare") < NeedNumber(b, line, "compare");
}
inline bool Greater(const Value& a, const Value& b, int line) {
    return NeedNumber(a, line, "compare") > NeedNumber(b, line, "compare");
}
inline Value ItemAt(const Value& list, const Value& index, int line) {
    double i = NeedNumber(index, line, "item index");
    const auto& items = list.Items();
    if (i < 1 || i > static_cast<double>(items.size()))
        Fail(line, "item " + ToString(index) + " is outside the list (" +
                       std::to_string(items.size()) + " items)");
    return items[static_cast<std::size_t>(i) - 1];
}
inline void Append(Value& list, const Value& item) {
    if (list.GetKind() != Value::Kind::List) list = Value::List({});
    list.Items().push_back(item);
}

struct HostObject {
    std::string name;
    double x = 0, y = 0, z = 0;
    double facing_x = 0, facing_z = -1;
    bool visible = true;
    bool deleted = false;
    std::string text;
    std::string group;
    std::string animation;
    std::string parent;
    std::map<std::string, Value> fields;
};

struct KeyState {
    std::set<std::string> down;
    std::set<std::string> pressed;
    std::set<std::string> released;
};

class Host;

class Script {
public:
    virtual ~Script() = default;
    virtual void Init() {}
    virtual void OnStart() {}
    virtual void OnUpdate() {}
    virtual void OnHit(Value /*other*/) {}
    virtual void OnLeave(Value /*other*/) {}

    Host* host_ = nullptr;
    std::string owner_;
    std::map<std::string, std::function<void(Value)>> events_;
};

class Host {
public:
    void AddObject(const std::string& name, double x, double y, double z,
                   const std::string& group = "");
    HostObject* FindObject(const std::string& name);
    const HostObject* FindObject(const std::string& name) const;
    void SetPosition(const std::string& name, double x, double y, double z);
    void SetText(const std::string& name, const std::string& text);
    std::string TextOf(const std::string& name) const;
    const std::vector<std::string>& Logs() const { return logs_; }
    double WaitedSeconds() const { return waited_; }

    void Attach(const std::string& owner, std::shared_ptr<Script> script);
    void Start();
    // One frame: set input/time, run OnUpdate, then hit/leave transitions
    // (approximate overlap: centre distance < 1.2m; real physics contact
    // reporting is a later slice).
    void Update(double dt, const KeyState& keys);

    // Called from generated code.
    Value Object(const std::string& name) { return Value::Object(name); }
    Value Find(const std::string& name);
    Value Group(const std::string& group);
    Value Parent(const std::string& owner);
    Value Children(const std::string& owner);
    Value GetField(const Value& object, const std::string& field);
    void SetField(const Value& object, const std::string& field,
                  const Value& value);
    Value Position(const Value& object);
    Value Distance(const Value& a, const Value& b);
    void MoveTo(const Value& object, const Value& x, const Value& y,
                const Value& z);
    void MoveBy(const Value& object, double dx, double dy, double dz);
    void Turn(const Value& object, const Value& degrees);
    void Push(const Value& object, const Value& amount);
    void SetVisible(const Value& object, bool visible);
    void PlayAnimation(const Value& object, const std::string& name);
    // Sound (v0.7 Play wiring): the engine adapter installs a player
    // that resolves the reference inside the project Assets/ folder and
    // starts playback. Returning false fills error; PlaySound then
    // fails with the original .omni line. No player installed (or no
    // audio device) is silent, never a crash.
    using SoundPlayer = std::function<bool(const std::string& reference,
                                           std::string& error)>;
    void SetSoundPlayer(SoundPlayer player) {
        sound_player_ = std::move(player);
    }
    void PlaySound(const Value& reference, int line);
    std::vector<std::string> DrainLogs() {
        std::vector<std::string> out;
        out.swap(logs_);
        return out;
    }
    void Log(const std::string& message) { logs_.push_back(message); }
    void Wait(double seconds) { waited_ += seconds; }
    bool KeyDown(const std::string& key) const {
        return keys_.down.count(key) != 0;
    }
    bool KeyPressed(const std::string& key) const {
        return keys_.pressed.count(key) != 0;
    }
    bool KeyReleased(const std::string& key) const {
        return keys_.released.count(key) != 0;
    }
    Value TimePassed() const { return Value(dt_); }
    void Send(const std::string& event, const Value& value);
    void Create(const std::string& kind, const Value& at);
    void Delete(const Value& object);
    void Expose(const std::string& owner, const std::string& name,
                Value* slot);
    void RegisterKind(const std::string& kind, const std::string& parent);
    const std::map<std::string, Value*>& Exposed() const {
        return exposed_;
    }

private:
    std::vector<HostObject> objects_;
    std::vector<std::shared_ptr<Script>> scripts_;
    std::vector<std::string> logs_;
    std::map<std::string, Value*> exposed_;
    std::map<std::string, std::string> kinds_;
    std::set<std::pair<std::string, std::string>> touching_;
    KeyState keys_;
    SoundPlayer sound_player_;
    double dt_ = 0;
    double waited_ = 0;
    bool started_ = false;
};

// Transpiler API (src/roe_omni_transpiler.cpp).
struct TranspileResult {
    bool success = false;
    std::string cpp;
    std::string error;
    int error_line = 0;
    std::vector<std::string> imports;
};
// stem becomes the generated class suffix (OmniScript_<stem>) and the
// Register<stem> function. source_name is used in #line directives.
TranspileResult TranspileOmni(const std::string& source,
                              const std::string& source_name,
                              const std::string& stem);

} // namespace roe::omni

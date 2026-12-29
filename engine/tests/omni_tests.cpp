// Omni Script tests: transpiler codegen/errors plus host basics.
// No framework, plain require() like the other engine tests.
// Generated code is checked as text here; compiling and running a
// generated script end to end is omni_pin_game_tests' job.
#include "roe_omni.h"

#include <iostream>
#include <memory>
#include <string>

namespace {
int failures = 0;
void require(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}
bool Contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

using roe::omni::TranspileOmni;
using roe::omni::TranspileResult;

TranspileResult Ok(const std::string& source, const char* what) {
    TranspileResult result = TranspileOmni(source, "test.omni", "Test");
    if (!result.success)
        std::cerr << "  (" << what << " failed at line "
                  << result.error_line << ": " << result.error << ")\n";
    require(result.success, what);
    return result;
}

void ErrAt(const std::string& source, int line, const char* what) {
    TranspileResult result = TranspileOmni(source, "test.omni", "Test");
    if (result.success || result.error_line != line)
        std::cerr << "  (" << what << ": success=" << result.success
                  << " line=" << result.error_line << " error='"
                  << result.error << "', wanted line " << line << ")\n";
    require(!result.success && result.error_line == line, what);
}
} // namespace

int main() {
    // ---- success shape: struct, Register, members, #line ----------
    {
        TranspileResult r = Ok(
            "show speed = 5\n"
            "score = 0\n"
            "\n"
            "on update:\n"
            "    add 1 to score\n",
            "basic script transpiles");
        require(Contains(r.cpp, "struct OmniScript_Test : "
                                "roe::omni::Script"),
                "generated struct name");
        require(Contains(r.cpp, "void RegisterTest(Host& host"),
                "generated Register function");
        require(Contains(r.cpp, "Value v_speed;") &&
                    Contains(r.cpp, "Value v_score;"),
                "top-level variables become members");
        require(Contains(r.cpp, "#line 5 \"test.omni\""),
                "#line carries the original line");
        require(Contains(r.cpp, "host_->Expose(owner_, \"speed\""),
                "show exposes the value");
        require(Contains(r.cpp, "void OnUpdate() override"),
                "on update becomes OnUpdate");
    }

    // ---- else unification: otherwise: is an error ------------------
    ErrAt("state = \"idle\"\n"
          "when state is:\n"
          "    \"idle\":\n"
          "        log \"idle\"\n"
          "    otherwise:\n"
          "        log \"other\"\n",
          5, "otherwise: in when is an error with its line");
    ErrAt("score = 0\n"
          "if score is 0:\n"
          "    log \"zero\"\n"
          "otherwise:\n"
          "    log \"other\"\n",
          4, "standalone otherwise: is an error with its line");

    // ---- add / take / remainder ------------------------------------
    {
        TranspileResult r = Ok(
            "score = 0\n"
            "health = 100\n"
            "on update:\n"
            "    add 1 to score\n"
            "    take 10 from health\n"
            "    rest = remainder of score divided by 10\n",
            "add/take/remainder transpile");
        require(Contains(r.cpp, "Add("), "add uses Add");
        require(Contains(r.cpp, "Sub(v_health"), "take uses Sub");
        require(Contains(r.cpp, "Remainder(v_score, Value(10), 6)"),
                "remainder uses Remainder with line");
    }

    // ---- division by zero: runtime error carries the line ----------
    {
        bool threw = false;
        try {
            (void)roe::omni::Div(roe::omni::Value(1),
                                 roe::omni::Value(0), 42);
        } catch (const roe::omni::OmniError& error) {
            threw = true;
            require(error.line == 42, "div-by-zero error line");
            require(Contains(error.what(), "zero"),
                    "div-by-zero error message");
        }
        require(threw, "Div by zero throws");
        // And generated code passes its own line to Div.
        TranspileResult r = Ok("score = 10\n"
                               "half = score / 2\n",
                               "division transpiles");
        require(Contains(r.cpp, "Div(v_score, Value(2), 2)"),
                "generated Div carries the .omni line");
    }

    // ---- fixed reassignment -----------------------------------------
    ErrAt("fixed max_health = 100\n"
          "max_health = 50\n",
          2, "reassigning fixed is an error with its line");
    ErrAt("fixed max_health = 100\n"
          "on update:\n"
          "    add 1 to max_health\n",
          3, "add to fixed is an error with its line");

    // ---- comments and indentation -----------------------------------
    ErrAt("score = 0 // start\n", 1,
          "trailing comment is an error with its line");
    Ok("// a comment on its own line\nscore = 0\n",
       "own-line comment is fine");
    ErrAt("on update:\n\tscore = 1\n", 2,
          "tab indentation is an error with its line");
    ErrAt("score = 0\n"
          "if score is 0:\n"
          "    log \"zero\"\n"
          "  log \"stray\"\n",
          4, "inconsistent indentation is an error with its line");
    ErrAt("    score = 0\n", 1,
          "indented top level is an error with its line");

    // ---- when / else, if / else if / else ---------------------------
    {
        TranspileResult r = Ok(
            "state = \"idle\"\n"
            "score = 0\n"
            "on update:\n"
            "    when state is:\n"
            "        \"idle\":\n"
            "            log \"idle\"\n"
            "        \"run\":\n"
            "            log \"run\"\n"
            "        else:\n"
            "            log \"other\"\n"
            "    if score is 100 or more:\n"
            "        log \"win\"\n"
            "    else if score is below 0:\n"
            "        log \"lose\"\n"
            "    else:\n"
            "        log \"playing\"\n",
            "when/else and if/else-if/else transpile");
        require(Contains(r.cpp, "Equal(_when"), "when compares cases");
        require(Contains(r.cpp, "else {"), "when else branch");
        require(Contains(r.cpp, "else if ("), "else if branch");
        require(Contains(r.cpp, "(!Less(v_score, Value(100), 11))"),
                "is 100 or more codegen");
        require(Contains(r.cpp, "Less(v_score, Value(0), 13)"),
                "is below codegen");
    }

    // ---- key input ---------------------------------------------------
    {
        TranspileResult r = Ok(
            "speed = 5\n"
            "on update:\n"
            "    if key W is down:\n"
            "        move forward by speed * time passed\n"
            "    if key Space is pressed:\n"
            "        log \"jump\"\n"
            "    if key Space is released:\n"
            "        log \"fall\"\n",
            "key input transpiles");
        require(Contains(r.cpp, "host_->KeyDown(\"W\")"),
                "key W is down codegen");
        require(Contains(r.cpp, "host_->KeyPressed(\"Space\")"),
                "key Space is pressed codegen");
        require(Contains(r.cpp, "host_->KeyReleased(\"Space\")"),
                "key Space is released codegen");
        require(Contains(r.cpp, "host_->TimePassed()"),
                "time passed codegen");
        require(Contains(r.cpp, "host_->MoveBy(host_->Object(owner_)"),
                "move forward by moves self");
    }

    // ---- find / group / for each ------------------------------------
    {
        TranspileResult r = Ok(
            "pins = nothing\n"
            "on start:\n"
            "    door = find \"Door\"\n"
            "    pins = group \"pins\"\n"
            "    for each pin in group \"pins\":\n"
            "        log pin\n"
            "    for each child in children:\n"
            "        make child visible\n",
            "find/group/for-each transpile");
        require(Contains(r.cpp, "host_->Find(\"Door\")"),
                "find codegen");
        require(Contains(r.cpp, "host_->Group(\"pins\")"),
                "group codegen");
        require(Contains(r.cpp, "host_->Children(owner_)"),
                "children codegen");
    }

    // ---- send with / on name(arg) ------------------------------------
    {
        TranspileResult r = Ok(
            "health = 100\n"
            "on hit(amount):\n"
            "    take amount from health\n"
            "on died:\n"
            "    log \"died\"\n"
            "do hurt:\n"
            "    send \"hit\" with 10\n"
            "    send \"died\"\n",
            "send/on-event transpile");
        require(Contains(r.cpp, "events_[\"hit\"] = [this](Value "
                                "v_amount)"),
                "on hit(amount) registers in constructor");
        require(Contains(r.cpp, "events_[\"died\"]"),
                "on died registers in constructor");
        require(Contains(r.cpp, "host_->Send(\"hit\", Value(10))"),
                "send with codegen");
        require(Contains(r.cpp, "host_->Send(\"died\", Value{})"),
                "send without value codegen");
        require(Contains(r.cpp, "Value Fn_hurt()"),
                "do becomes Fn_ method");
    }

    // ---- make visible / verbs ----------------------------------------
    {
        TranspileResult r = Ok(
            "on start:\n"
            "    make Player visible\n"
            "    make Door invisible\n"
            "    move Player to x 1, y 2, z 3\n"
            "    turn Player by 90 degrees\n"
            "    push Player forward by 5\n"
            "    play animation \"run\" on Player\n"
            "    create enemy at Door\n"
            "    wait 1 second\n"
            "    delete self\n",
            "verbs transpile");
        require(Contains(r.cpp, "host_->SetVisible(host_->Object("
                                "\"Player\"), true)"),
                "make visible codegen");
        require(Contains(r.cpp, "host_->SetVisible(host_->Object("
                                "\"Door\"), false)"),
                "make invisible codegen");
        require(Contains(r.cpp, "host_->MoveTo("), "move to codegen");
        require(Contains(r.cpp, "host_->Turn("), "turn codegen");
        require(Contains(r.cpp, "host_->Push("), "push codegen");
        require(Contains(r.cpp,
                         "host_->PlayAnimation(host_->Object(\"Player\"), "
                         "\"run\")"),
                "play animation codegen");
        require(Contains(r.cpp, "host_->Create(\"enemy\""),
                "create codegen");
        require(Contains(r.cpp, "host_->Wait("), "wait codegen");
        require(Contains(r.cpp, "host_->Delete(host_->Object(owner_))"),
                "delete self codegen");
    }

    // ---- log interpolation -------------------------------------------
    {
        TranspileResult r = Ok(
            "score = 0\n"
            "on update:\n"
            "    log \"score is {score}\"\n"
            "    ScoreText.text = \"Score {score} / 6\"\n"
            "    Game.score = score\n",
            "interpolation transpiles");
        require(Contains(r.cpp, "StrCat({Value(\"score is \"), "
                                "v_score})"),
                "log interpolation codegen");
        require(Contains(r.cpp, "host_->Log(ToString(StrCat("),
                "log wraps interpolation");
        require(Contains(r.cpp, "host_->SetField(host_->Object("
                                "\"ScoreText\"), \"text\""),
                "ScoreText.text assignment codegen");
        require(Contains(r.cpp, "host_->SetField(host_->Object("
                                "\"Game\"), \"score\", v_score)"),
                "Game.score assignment codegen");
    }

    // ---- lists, values, position, distance, color, import, kind -----
    {
        TranspileResult r = Ok(
            "import \"enemy.omni\"\n"
            "color = #3a7bd5\n"
            "items = list of \"sword\", \"shield\"\n"
            "empty = list of\n"
            "stats = values of health = 100, speed = 5\n"
            "kind Enemy:\n"
            "    health = 10\n"
            "kind Boss is Enemy:\n"
            "    health = 100\n"
            "on start:\n"
            "    first = item 1 in items\n"
            "    hp = stats.health\n"
            "    add \"potion\" to items\n"
            "    here = position of Player\n"
            "    far = distance from Player to Door\n"
            "    repeat 3 times:\n"
            "        log first\n"
            "    repeat:\n"
            "        stop repeating\n"
            "    while hp is above 0:\n"
            "        skip this time\n",
            "lists/values/kind/loops transpile");
        require(r.imports.size() == 1 && r.imports[0] == "enemy.omni",
                "import is recorded");
        require(Contains(r.cpp, "Value(\"#3a7bd5\")"),
                "color is a string value");
        require(Contains(r.cpp, "Value::List({Value(\"sword\")"),
                "list of codegen");
        require(Contains(r.cpp, "Value::List({})"),
                "empty list of codegen");
        require(Contains(r.cpp, "Value::Values({{\"health\""),
                "values of codegen");
        require(Contains(r.cpp, "ItemAt(v_items, Value(1), 11)"),
                "item N in codegen is 1-based helper");
        require(Contains(r.cpp, "Append(v_items"),
                "add to list appends");
        require(Contains(r.cpp, "host_->Position("),
                "position of codegen");
        require(Contains(r.cpp, "host_->Distance("),
                "distance codegen");
        require(Contains(r.cpp, "host_->RegisterKind(\"Boss\", "
                                "\"Enemy\")"),
                "kind inheritance registers");
        require(Contains(r.cpp, "break;"), "stop repeating is break");
        require(Contains(r.cpp, "continue;"), "skip this time is continue");
    }

    // ---- functions, locals, typo protection --------------------------
    {
        TranspileResult r = Ok(
            "health = 100\n"
            "do damage(amount):\n"
            "    health = health - amount\n"
            "    doubled = amount * 2\n"
            "    return health\n"
            "on update:\n"
            "    left = damage(10)\n"
            "    if left is 0 or less and not false:\n"
            "        log \"down\"\n",
            "functions and locals transpile");
        require(Contains(r.cpp, "Value Fn_damage(Value a_amount)"),
                "do with argument signature");
        require(Contains(r.cpp, "Value v_doubled;"),
                "function local declared in prologue");
        require(Contains(r.cpp, "v_health = Sub(v_health, a_amount"),
                "assigning a member inside a function");
        require(Contains(r.cpp, "Fn_damage(Value(10))"),
                "function call codegen");
    }
    ErrAt("score = 0\n"
          "on update:\n"
          "    log scroe\n",
          3, "unknown lowercase name is an error with its line");
    ErrAt("on update:\n"
          "    jump()\n",
          2, "calling an undefined function is an error");
    ErrAt("on update:\n"
          "    stop repeating\n",
          2, "stop repeating outside a loop is an error");
    Ok("on hit other:\n"
       "    log other\n"
       "on leave other:\n"
       "    log \"left\"\n",
       "on hit/leave other transpile");

    // ---- host basics --------------------------------------------------
    {
        struct Probe : roe::omni::Script {
            int starts = 0;
            int updates = 0;
            int hits = 0;
            int leaves = 0;
            std::string last_other;
            void OnStart() override { ++starts; }
            void OnUpdate() override { ++updates; }
            void OnHit(roe::omni::Value other) override {
                ++hits;
                last_other = other.AsString();
            }
            void OnLeave(roe::omni::Value) override { ++leaves; }
        };
        roe::omni::Host host;
        host.AddObject("Player", 0, 0, 0);
        host.AddObject("Pin", 5, 0, 0, "pins");
        auto probe = std::make_shared<Probe>();
        host.Attach("Player", probe);
        host.Start();
        require(probe->starts == 1, "host Start fires OnStart once");

        roe::omni::KeyState keys;
        host.Update(1.0 / 60.0, keys);
        require(probe->updates == 1, "host Update fires OnUpdate");
        require(probe->hits == 0, "no hit while far apart");

        host.SetPosition("Pin", 0.5, 0, 0);
        host.Update(1.0 / 60.0, keys);
        require(probe->hits == 1 && probe->last_other == "Pin",
                "hit transition fires OnHit with the other object");
        host.Update(1.0 / 60.0, keys);
        require(probe->hits == 1, "staying overlapped does not re-hit");

        host.SetPosition("Pin", 5, 0, 0);
        host.Update(1.0 / 60.0, keys);
        require(probe->leaves == 1, "separating fires OnLeave");
    }

    if (failures != 0) return 1;
    std::cout << "omni tests passed\n";
    return 0;
}

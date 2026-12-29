// Omni Script transpiler: .omni source -> C++ against roe_omni.h.
//
// Grammar is docs/OMNI_SCRIPT.md (decided by rintaro). This is the
// minimal v0.7 slice: indentation blocks, assignment variables,
// word conditions, do/on, when/else, repeat/for each/while, the
// sentence verbs, lists/values, interpolation, colors, kinds and
// import (recorded, not merged). Anything outside the slice is a
// transpile error carrying the original .omni line, never a silent
// miscompile: `otherwise:` (unified into `else:`), trailing
// comments, tabs, reassigning a `fixed` name, and reading an unknown
// lowercase name (typo protection; bare Capitalized names are scene
// objects) all stop here with a line number.
//
// Generated shape (INTERFACE contract): one
// `OmniScript_<Stem> : roe::omni::Script` in roe::omni::generated,
// top-level variables as Value members, top-level statements in
// Init(), `do` as Fn_<name>, on start/update/hit/leave as overrides,
// other `on name:` handlers registered into events_ in the
// constructor, and a Register<Stem>(host, owner) function. A #line
// directive precedes every statement's code so compiler and runtime
// errors point at the .omni line.
#include "roe_omni.h"

#include <cctype>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace roe::omni {
namespace {

// ---------------------------------------------------------------- lines

struct Line {
    int no = 0;
    int indent = 0;
    std::string text; // trimmed
};

[[noreturn]] void FailAt(int line, const std::string& message) {
    throw OmniError(line, message);
}

std::string Trim(const std::string& s) {
    std::size_t b = s.find_first_not_of(" \r");
    if (b == std::string::npos) return "";
    std::size_t e = s.find_last_not_of(" \r");
    return s.substr(b, e - b + 1);
}

bool StartsWith(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}

// True when the line ends with a ':' outside any string literal:
// that is a block header (`if ...:`, `"idle":`, `else:`).
bool EndsWithHeaderColon(const std::string& text) {
    if (text.empty() || text.back() != ':') return false;
    bool in_string = false;
    for (std::size_t i = 0; i + 1 < text.size(); ++i) {
        char c = text[i];
        if (in_string && c == '\\') { ++i; continue; }
        if (c == '"') in_string = !in_string;
    }
    return !in_string;
}

std::vector<Line> SplitLines(const std::string& source) {
    std::vector<Line> lines;
    std::string current;
    int no = 1;
    auto flush = [&]() {
        std::string raw = current;
        current.clear();
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        if (raw.find('\t') != std::string::npos)
            FailAt(no, "tabs are not allowed; indent with spaces");
        std::size_t indent = 0;
        while (indent < raw.size() && raw[indent] == ' ') ++indent;
        std::string text = Trim(raw);
        if (text.empty() || StartsWith(text, "//")) return;
        // A comment is // on its own line only.
        bool in_string = false;
        for (std::size_t i = 0; i + 1 < text.size(); ++i) {
            char c = text[i];
            if (in_string && c == '\\') { ++i; continue; }
            if (c == '"') in_string = !in_string;
            if (!in_string && c == '/' && text[i + 1] == '/')
                FailAt(no, "comments go on their own line above the "
                           "statement, not after it");
        }
        lines.push_back(Line{no, static_cast<int>(indent), text});
    };
    for (char c : source) {
        if (c == '\n') { flush(); ++no; }
        else current += c;
    }
    flush();
    return lines;
}

// --------------------------------------------------------------- tokens

struct Token {
    enum class Kind { Ident, Number, String, Color, Symbol } kind;
    std::string text; // ident / number / raw string inner / color / symbol
};

bool IsIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}
bool IsIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

std::vector<Token> Tokenize(const std::string& text, int line) {
    std::vector<Token> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        char c = text[i];
        if (c == ' ') { ++i; continue; }
        if (IsIdentStart(c)) {
            std::size_t b = i;
            while (i < text.size() && IsIdentChar(text[i])) ++i;
            tokens.push_back({Token::Kind::Ident, text.substr(b, i - b)});
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1 < text.size() &&
             std::isdigit(static_cast<unsigned char>(text[i + 1])))) {
            std::size_t b = i;
            bool dot = false;
            while (i < text.size() &&
                   (std::isdigit(static_cast<unsigned char>(text[i])) ||
                    (text[i] == '.' && !dot && i + 1 < text.size() &&
                     std::isdigit(
                         static_cast<unsigned char>(text[i + 1]))))) {
                if (text[i] == '.') dot = true;
                ++i;
            }
            tokens.push_back({Token::Kind::Number, text.substr(b, i - b)});
            continue;
        }
        if (c == '"') {
            ++i;
            std::string inner;
            bool closed = false;
            while (i < text.size()) {
                if (text[i] == '\\' && i + 1 < text.size()) {
                    inner += text[i];
                    inner += text[i + 1];
                    i += 2;
                    continue;
                }
                if (text[i] == '"') { closed = true; ++i; break; }
                inner += text[i++];
            }
            if (!closed) FailAt(line, "this string has no closing quote");
            tokens.push_back({Token::Kind::String, inner});
            continue;
        }
        if (c == '#') {
            std::size_t b = i++;
            while (i < text.size() &&
                   std::isxdigit(static_cast<unsigned char>(text[i])))
                ++i;
            std::string color = text.substr(b, i - b);
            std::size_t digits = color.size() - 1;
            if (digits != 3 && digits != 4 && digits != 6 && digits != 8)
                FailAt(line, "'" + color +
                                 "' is not a color; write #fff or #3a7bd5");
            tokens.push_back({Token::Kind::Color, color});
            continue;
        }
        if (std::string("(),.=+-*/:").find(c) != std::string::npos) {
            tokens.push_back({Token::Kind::Symbol, std::string(1, c)});
            ++i;
            continue;
        }
        FailAt(line, std::string("unexpected character '") + c +
                         "'; comparisons are words (is, is below, "
                         "is 100 or more), not symbols");
    }
    return tokens;
}

std::string CppEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

// Resolve the escapes of a raw .omni string inner into real text.
std::string Unescape(const std::string& raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char n = raw[++i];
            switch (n) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                default: out += n; break; // \" \\ \{ and friends
            }
        } else {
            out += raw[i];
        }
    }
    return out;
}

bool IsCapitalized(const std::string& name) {
    return !name.empty() &&
           std::isupper(static_cast<unsigned char>(name[0])) != 0;
}

// Words that cannot name a variable or a `do` function.
bool IsReserved(const std::string& name) {
    static const std::set<std::string> reserved = {
        "if", "else", "otherwise", "when", "repeat", "while", "for",
        "do", "on", "kind", "return", "import", "show", "fixed",
        "true", "false", "nothing", "and", "or", "not", "is",
        "self", "parent", "children", "stop", "skip",
    };
    return reserved.count(name) != 0;
}

std::string SanitizeStem(const std::string& stem) {
    std::string out;
    for (char c : stem)
        if (IsIdentChar(c)) out += c;
    if (out.empty()) return "Script";
    if (std::isdigit(static_cast<unsigned char>(out[0]))) out = "S" + out;
    return out;
}

// ------------------------------------------------------------ transpiler

struct Ctx {
    // Local name -> generated C++ name (params and function locals).
    std::map<std::string, std::string> locals;
    bool top_level = false;   // Init() sequence (do/on/kind allowed)
    bool in_function = false; // inside do/on (locals were pre-scanned)
    bool return_value = false; // do: `return expr` allowed
    int loop_depth = 0;
};

class Transpiler {
public:
    Transpiler(std::vector<Line> lines, std::string source_name,
               std::string stem)
        : lines_(std::move(lines)),
          source_name_(std::move(source_name)),
          stem_(SanitizeStem(stem)) {}

    std::vector<std::string> imports;

    std::string Run() {
        PreScan();
        std::string init_body;
        Ctx ctx;
        ctx.top_level = true;
        std::size_t pos = 0;
        GenSequence(pos, lines_.size(), 0, ctx, init_body, 2);
        if (pos < lines_.size())
            FailAt(lines_[pos].no, "unexpected indentation");

        std::string out;
        out += "// Generated by roe_omnic from " + source_name_ +
               ". Do not edit; edit the .omni script.\n";
        out += "#include \"roe_omni.h\"\n\n";
        out += "#include <memory>\n#include <string>\n#include <utility>\n"
               "#include <vector>\n\n";
        out += "namespace roe::omni::generated {\n\n";
        out += "struct OmniScript_" + stem_ + " : roe::omni::Script {\n";
        for (const auto& member : member_order_)
            out += "    Value v_" + member + ";\n";
        if (!events_body_.empty()) {
            out += "\n    OmniScript_" + stem_ + "() {\n";
            out += events_body_;
            out += "    }\n";
        }
        out += "\n    void Init() override {\n";
        out += init_body;
        out += "    }\n";
        out += handlers_body_;
        out += functions_body_;
        out += "};\n\n";
        out += "void Register" + stem_ +
               "(Host& host, const std::string& owner) {\n";
        out += "    auto script = std::make_shared<OmniScript_" + stem_ +
               ">();\n";
        out += "    host.Attach(owner, script);\n";
        out += "}\n\n";
        out += "} // namespace roe::omni::generated\n\n";
        // C entry point so Play can load the compiled script as a
        // shared library and register it without knowing the mangled
        // C++ name.
        out += "extern \"C\" void RoeOmniRegister_" + stem_ +
               "(void* host, const char* owner) {\n";
        out += "    roe::omni::generated::Register" + stem_ +
               "(*static_cast<roe::omni::Host*>(host), owner ? owner : \"\");\n";
        out += "}\n";
        return out;
    }

private:
    std::vector<Line> lines_;
    std::string source_name_;
    std::string stem_;

    std::vector<std::string> member_order_;
    std::set<std::string> members_;
    std::set<std::string> fixed_;
    std::map<std::string, std::vector<std::string>> functions_;
    std::set<std::string> handlers_; // start/update/hit/leave/event names
    std::string events_body_;        // constructor registrations
    std::string handlers_body_;      // OnStart/OnUpdate/OnHit/OnLeave
    std::string functions_body_;     // Fn_<name> methods
    int unique_ = 0;

    std::string LineDirective(int no, int depth) const {
        return std::string(depth * 4, ' ') + "#line " +
               std::to_string(no) + " \"" + CppEscape(source_name_) +
               "\"\n";
    }
    static std::string Pad(int depth) { return std::string(depth * 4, ' '); }

    // ------------------------------------------------------------ prescan

    // Collect top-level members, fixed names and `do` signatures so
    // bodies can tell members from locals and calls from typos.
    void PreScan() {
        std::string top; // first word of the current top-level block
        for (const Line& line : lines_) {
            std::string text = line.text;
            if (EndsWithHeaderColon(text)) text.pop_back();
            std::vector<Token> tokens = Tokenize(text, line.no);
            if (tokens.empty()) continue;
            if (line.indent == 0) {
                top = tokens[0].kind == Token::Kind::Ident
                          ? tokens[0].text
                          : "";
                if (top == "do") RegisterFunction(tokens, line.no);
            }
            const bool in_body = line.indent > 0 &&
                                 (top == "do" || top == "on" ||
                                  top == "kind");
            if (in_body) continue;
            if (tokens.size() >= 4 && tokens[0].text == "for" &&
                tokens[1].text == "each" &&
                tokens[2].kind == Token::Kind::Ident &&
                !IsCapitalized(tokens[2].text) &&
                !IsReserved(tokens[2].text) &&
                members_.insert(tokens[2].text).second)
                member_order_.push_back(tokens[2].text);
            // [show|fixed] name = ...  |  name = ...
            std::size_t at = 0;
            bool is_fixed = false;
            if (tokens[0].kind == Token::Kind::Ident &&
                (tokens[0].text == "show" || tokens[0].text == "fixed")) {
                is_fixed = tokens[0].text == "fixed";
                at = 1;
            }
            if (at + 1 < tokens.size() &&
                tokens[at].kind == Token::Kind::Ident &&
                tokens[at + 1].kind == Token::Kind::Symbol &&
                tokens[at + 1].text == "=" &&
                !IsCapitalized(tokens[at].text) &&
                !IsReserved(tokens[at].text)) {
                const std::string& name = tokens[at].text;
                if (is_fixed && members_.count(name) != 0 &&
                    fixed_.count(name) == 0)
                    FailAt(line.no, "'" + name +
                                        "' is already assigned above; "
                                        "declare it fixed first");
                if (members_.insert(name).second)
                    member_order_.push_back(name);
                if (is_fixed) fixed_.insert(name);
            }
        }
    }

    void RegisterFunction(const std::vector<Token>& tokens, int line) {
        // do name:  |  do name(arg, ...):
        if (tokens.size() < 2 || tokens[1].kind != Token::Kind::Ident)
            FailAt(line, "write a function as: do name: or do name(arg):");
        const std::string& name = tokens[1].text;
        if (IsReserved(name) || IsCapitalized(name))
            FailAt(line, "'" + name + "' cannot be a function name");
        std::vector<std::string> params;
        std::size_t i = 2;
        if (i < tokens.size()) {
            if (tokens[i].text != "(")
                FailAt(line, "write a function as: do " + name +
                                 ": or do " + name + "(arg):");
            ++i;
            while (i < tokens.size() && tokens[i].text != ")") {
                if (tokens[i].kind != Token::Kind::Ident ||
                    IsReserved(tokens[i].text) ||
                    IsCapitalized(tokens[i].text))
                    FailAt(line, "function arguments are plain names, "
                                 "like do damage(amount):");
                params.push_back(tokens[i].text);
                ++i;
                if (i < tokens.size() && tokens[i].text == ",") ++i;
                else break;
            }
            if (i >= tokens.size() || tokens[i].text != ")" ||
                i + 1 != tokens.size())
                FailAt(line, "write a function as: do " + name +
                                 "(arg, arg):");
        }
        std::set<std::string> seen;
        for (const auto& param : params)
            if (!seen.insert(param).second)
                FailAt(line, "argument '" + param + "' is listed twice");
        if (!functions_.emplace(name, params).second)
            FailAt(line, "there are already two functions called '" +
                             name + "'");
    }

    // Locals of a do/on body: every assigned name that is not a
    // top-level member, plus for-each variables. Declared once in the
    // prologue, so assignment order inside blocks cannot strand a
    // name in a narrower C++ scope than the script sees.
    std::vector<std::string> ScanLocals(std::size_t begin, std::size_t end,
                                        const Ctx& ctx) {
        std::vector<std::string> order;
        std::set<std::string> seen;
        for (std::size_t i = begin; i < end; ++i) {
            std::string text = lines_[i].text;
            if (EndsWithHeaderColon(text)) text.pop_back();
            std::vector<Token> tokens = Tokenize(text, lines_[i].no);
            std::string candidate;
            if (tokens.size() >= 2 &&
                tokens[0].kind == Token::Kind::Ident &&
                tokens[1].kind == Token::Kind::Symbol &&
                tokens[1].text == "=")
                candidate = tokens[0].text;
            if (tokens.size() >= 4 && tokens[0].text == "for" &&
                tokens[1].text == "each" &&
                tokens[2].kind == Token::Kind::Ident)
                candidate = tokens[2].text;
            if (candidate.empty() || IsCapitalized(candidate) ||
                IsReserved(candidate) || members_.count(candidate) != 0 ||
                ctx.locals.count(candidate) != 0)
                continue;
            if (seen.insert(candidate).second) order.push_back(candidate);
        }
        return order;
    }

    // --------------------------------------------------------- expressions

    struct Expr {
        std::string code;
        bool is_call = false;
    };

    struct Parser {
        Transpiler& t;
        std::vector<Token> tokens;
        std::size_t pos = 0;
        int line = 0;
        const Ctx& ctx;

        bool AtEnd() const { return pos >= tokens.size(); }
        const Token* Peek(std::size_t ahead = 0) const {
            return pos + ahead < tokens.size() ? &tokens[pos + ahead]
                                               : nullptr;
        }
        bool PeekIdent(const char* word, std::size_t ahead = 0) const {
            const Token* tok = Peek(ahead);
            return tok && tok->kind == Token::Kind::Ident &&
                   tok->text == word;
        }
        bool PeekSymbol(const char* symbol, std::size_t ahead = 0) const {
            const Token* tok = Peek(ahead);
            return tok && tok->kind == Token::Kind::Symbol &&
                   tok->text == symbol;
        }
        Token Take() {
            if (AtEnd()) FailAt(line, "this line ends too early");
            return tokens[pos++];
        }
        bool EatIdent(const char* word) {
            if (!PeekIdent(word)) return false;
            ++pos;
            return true;
        }
        bool EatSymbol(const char* symbol) {
            if (!PeekSymbol(symbol)) return false;
            ++pos;
            return true;
        }
        void ExpectIdent(const char* word, const std::string& what) {
            if (!EatIdent(word)) FailAt(line, what);
        }
        void ExpectSymbol(const char* symbol, const std::string& what) {
            if (!EatSymbol(symbol)) FailAt(line, what);
        }
        void ExpectEnd(const std::string& what) {
            if (!AtEnd()) FailAt(line, what);
        }

        Expr ParseExpr() { return ParseAdd(); }

        Expr ParseAdd() {
            Expr left = ParseMul();
            while (PeekSymbol("+") || PeekSymbol("-")) {
                std::string op = Take().text;
                Expr right = ParseMul();
                left.code = std::string(op == "+" ? "Add(" : "Sub(") +
                            left.code + ", " + right.code + ", " +
                            std::to_string(line) + ")";
                left.is_call = false;
            }
            return left;
        }

        Expr ParseMul() {
            Expr left = ParseUnary();
            while (PeekSymbol("*") || PeekSymbol("/")) {
                std::string op = Take().text;
                Expr right = ParseUnary();
                left.code = std::string(op == "*" ? "Mul(" : "Div(") +
                            left.code + ", " + right.code + ", " +
                            std::to_string(line) + ")";
                left.is_call = false;
            }
            return left;
        }

        Expr ParseUnary() {
            if (EatSymbol("-")) {
                Expr inner = ParseUnary();
                return {"Neg(" + inner.code + ", " + std::to_string(line) +
                            ")",
                        false};
            }
            if (EatIdent("not")) {
                Expr inner = ParseUnary();
                return {"Value(!Truthy(" + inner.code + "))", false};
            }
            return ParsePostfix();
        }

        Expr ParsePostfix() {
            Expr base = ParsePrimary();
            while (PeekSymbol(".")) {
                ++pos;
                const Token* field = Peek();
                if (!field || field->kind != Token::Kind::Ident)
                    FailAt(line, "write a field as object.field");
                std::string name = Take().text;
                if (PeekSymbol("("))
                    FailAt(line, "calling " + name +
                                     "() on an object is not supported "
                                     "yet; use a verb (make, move, push, "
                                     "delete) or a do function");
                base.code = "host_->GetField(" + base.code + ", \"" +
                            CppEscape(name) + "\")";
                base.is_call = false;
            }
            return base;
        }

        Expr ParsePrimary() {
            const Token* tok = Peek();
            if (!tok) FailAt(line, "this line ends too early");
            if (tok->kind == Token::Kind::Number) {
                std::string number = Take().text;
                if (number[0] == '.') number = "0" + number;
                return {"Value(" + number + ")", false};
            }
            if (tok->kind == Token::Kind::Color)
                return {"Value(\"" + Take().text + "\")", false};
            if (tok->kind == Token::Kind::String)
                return {t.StringCode(Take().text, line, ctx), false};
            if (EatSymbol("(")) {
                Expr inner = ParseExpr();
                ExpectSymbol(")", "this '(' has no closing ')'");
                inner.code = "(" + inner.code + ")";
                inner.is_call = false;
                return inner;
            }
            if (tok->kind != Token::Kind::Ident)
                FailAt(line, "unexpected '" + tok->text + "'");
            const std::string name = tok->text;

            // Word constructs. Each only triggers in its full form, so
            // plain variables called time/position/... still work.
            if (name == "true") { ++pos; return {"Value(true)", false}; }
            if (name == "false") { ++pos; return {"Value(false)", false}; }
            if (name == "nothing") { ++pos; return {"Value{}", false}; }
            if (name == "list" && PeekIdent("of", 1)) {
                pos += 2;
                std::string items;
                if (!AtEnd() && !PeekSymbol(")")) {
                    while (true) {
                        Expr item = ParseExpr();
                        if (!items.empty()) items += ", ";
                        items += item.code;
                        if (!EatSymbol(",")) break;
                        if (AtEnd() || PeekSymbol(")")) break;
                    }
                }
                return {"Value::List({" + items + "})", false};
            }
            if (name == "values" && PeekIdent("of", 1)) {
                pos += 2;
                std::string fields;
                while (true) {
                    const Token* key = Peek();
                    if (!key || key->kind != Token::Kind::Ident)
                        FailAt(line, "write values as: values of "
                                     "health = 100, speed = 5");
                    std::string field = Take().text;
                    ExpectSymbol("=", "write values as: values of "
                                      "health = 100, speed = 5");
                    Expr value = ParseExpr();
                    if (!fields.empty()) fields += ", ";
                    fields += "{\"" + CppEscape(field) + "\", " +
                              value.code + "}";
                    if (!EatSymbol(",")) break;
                }
                return {"Value::Values({" + fields + "})", false};
            }
            // item N in list, but a plain variable may also be
            // called item (for each item in items: log item).
            bool item_construct = false;
            if (name == "item") {
                int depth = 0;
                for (std::size_t i = pos + 1; i < tokens.size(); ++i) {
                    const Token& tok = tokens[i];
                    if (tok.kind == Token::Kind::Symbol &&
                        tok.text == "(")
                        ++depth;
                    if (tok.kind == Token::Kind::Symbol &&
                        tok.text == ")") {
                        if (depth == 0) break;
                        --depth;
                    }
                    if (depth == 0 && tok.kind == Token::Kind::Symbol &&
                        tok.text == ",")
                        break;
                    if (depth == 0 && tok.kind == Token::Kind::Ident &&
                        tok.text == "in" && i > pos + 1) {
                        item_construct = true;
                        break;
                    }
                }
            }
            if (item_construct) {
                ++pos;
                Expr index = ParseAdd();
                ExpectIdent("in", "write: item 1 in items");
                Expr list = ParseUnary();
                return {"ItemAt(" + list.code + ", " + index.code + ", " +
                            std::to_string(line) + ")",
                        false};
            }
            if (name == "position" && PeekIdent("of", 1)) {
                pos += 2;
                Expr object = ParsePostfix();
                return {"host_->Position(" + object.code + ")", false};
            }
            if (name == "distance" && PeekIdent("from", 1)) {
                pos += 2;
                Expr from = ParsePostfix();
                ExpectIdent("to", "write: distance from Player to Door");
                Expr to = ParsePostfix();
                return {"host_->Distance(" + from.code + ", " + to.code +
                            ")",
                        false};
            }
            if ((name == "find" || name == "group") &&
                Peek(1) && Peek(1)->kind == Token::Kind::String) {
                ++pos;
                std::string target = Unescape(Take().text);
                return {"host_->" +
                            std::string(name == "find" ? "Find" : "Group") +
                            "(\"" + CppEscape(target) + "\")",
                        false};
            }
            if (name == "time" && PeekIdent("passed", 1)) {
                pos += 2;
                return {"host_->TimePassed()", false};
            }
            if (name == "key" && Peek(1) &&
                Peek(1)->kind == Token::Kind::Ident &&
                PeekIdent("is", 2)) {
                pos += 2; // key <Name>
                std::string key = tokens[pos - 1].text;
                ++pos; // is
                std::string method;
                if (EatIdent("down")) method = "KeyDown";
                else if (EatIdent("pressed")) method = "KeyPressed";
                else if (EatIdent("released")) method = "KeyReleased";
                else
                    FailAt(line, "write: key W is down / is pressed / "
                                 "is released");
                return {"Value(host_->" + method + "(\"" +
                            CppEscape(key) + "\"))",
                        false};
            }
            if (name == "remainder" && PeekIdent("of", 1)) {
                pos += 2;
                Expr left = ParseAdd();
                ExpectIdent("divided",
                            "write: remainder of score divided by 10");
                ExpectIdent("by",
                            "write: remainder of score divided by 10");
                Expr right = ParseUnary();
                return {"Remainder(" + left.code + ", " + right.code +
                            ", " + std::to_string(line) + ")",
                        false};
            }

            ++pos; // the identifier itself
            if (PeekSymbol("(")) {
                // A call: only do functions are callable.
                auto fn = t.functions_.find(name);
                if (fn == t.functions_.end()) {
                    if (t.IsVariable(name, ctx))
                        FailAt(line, "'" + name +
                                         "' is a value, not a function");
                    FailAt(line, "there is no function called '" + name +
                                     "'; define it with do " + name + ":");
                }
                ++pos; // (
                std::string args;
                std::size_t count = 0;
                if (!PeekSymbol(")")) {
                    while (true) {
                        Expr arg = ParseExpr();
                        if (!args.empty()) args += ", ";
                        args += arg.code;
                        ++count;
                        if (!EatSymbol(",")) break;
                    }
                }
                ExpectSymbol(")", "this call has no closing ')'");
                if (count != fn->second.size())
                    FailAt(line, name + " takes " +
                                     std::to_string(fn->second.size()) +
                                     " value(s), but " +
                                     std::to_string(count) + " were given");
                return {"Fn_" + name + "(" + args + ")", true};
            }
            return {t.ResolveIdent(name, line, ctx), false};
        }

        // Word conditions: is / is not / is below / is above /
        // is N or more / is N or less, and/or/not, bare truthy.
        std::string ParseCondition() { return ParseOr(); }

        std::string ParseOr() {
            std::string left = ParseAnd();
            while (PeekIdent("or") && !PeekIdent("more", 1) &&
                   !PeekIdent("less", 1)) {
                ++pos;
                left = "(" + left + " || " + ParseAnd() + ")";
            }
            return left;
        }

        std::string ParseAnd() {
            std::string left = ParseNot();
            while (EatIdent("and"))
                left = "(" + left + " && " + ParseNot() + ")";
            return left;
        }

        std::string ParseNot() {
            if (EatIdent("not")) return "(!" + ParseNot() + ")";
            return ParseComparison();
        }

        std::string ParseComparison() {
            // (a and b) style grouping, when the parentheses hold a
            // condition rather than a value.
            if (PeekSymbol("(") && ParenHoldsCondition()) {
                ++pos;
                std::string inner = ParseCondition();
                ExpectSymbol(")", "this '(' has no closing ')'");
                return "(" + inner + ")";
            }
            Expr left = ParseAdd();
            if (!EatIdent("is")) return "Truthy(" + left.code + ")";
            std::string line_arg = ", " + std::to_string(line) + ")";
            if (EatIdent("not")) {
                Expr right = ParseAdd();
                return "(!Equal(" + left.code + ", " + right.code + "))";
            }
            if (EatIdent("below")) {
                Expr right = ParseAdd();
                return "Less(" + left.code + ", " + right.code + line_arg;
            }
            if (EatIdent("above")) {
                Expr right = ParseAdd();
                return "Greater(" + left.code + ", " + right.code +
                       line_arg;
            }
            if (PeekIdent("down") || PeekIdent("pressed") ||
                PeekIdent("released"))
                FailAt(line, "key input is written: key W is down");
            Expr right = ParseAdd();
            if (PeekIdent("or") &&
                (PeekIdent("more", 1) || PeekIdent("less", 1))) {
                bool more = PeekIdent("more", 1);
                pos += 2;
                // or more = at least = not below; or less = not above.
                return std::string("(!") + (more ? "Less(" : "Greater(") +
                       left.code + ", " + right.code + line_arg + ")";
            }
            return "Equal(" + left.code + ", " + right.code + ")";
        }

        bool ParenHoldsCondition() const {
            int depth = 0;
            for (std::size_t i = pos; i < tokens.size(); ++i) {
                const Token& tok = tokens[i];
                if (tok.kind == Token::Kind::Symbol && tok.text == "(")
                    ++depth;
                if (tok.kind == Token::Kind::Symbol && tok.text == ")") {
                    if (--depth == 0) {
                        // (value) is ... is a comparison, not grouping.
                        const Token* after =
                            i + 1 < tokens.size() ? &tokens[i + 1] : nullptr;
                        return !(after &&
                                 after->kind == Token::Kind::Ident &&
                                 after->text == "is");
                    }
                }
                if (depth == 1 && tok.kind == Token::Kind::Ident &&
                    (tok.text == "and" || tok.text == "or" ||
                     tok.text == "is"))
                    return true;
            }
            return false;
        }
    };

    bool IsVariable(const std::string& name, const Ctx& ctx) const {
        return ctx.locals.count(name) != 0 || members_.count(name) != 0;
    }

    std::string ResolveIdent(const std::string& name, int line,
                             const Ctx& ctx) {
        if (name == "self") return "host_->Object(owner_)";
        if (name == "parent") return "host_->Parent(owner_)";
        if (name == "children") return "host_->Children(owner_)";
        auto local = ctx.locals.find(name);
        if (local != ctx.locals.end()) return local->second;
        if (members_.count(name) != 0) return "v_" + name;
        if (functions_.count(name) != 0)
            FailAt(line, "'" + name + "' is a function; call it as " +
                             name + "()");
        if (IsCapitalized(name))
            return "host_->Object(\"" + CppEscape(name) + "\")";
        FailAt(line, "unknown name '" + name +
                         "'; if it is a scene object, write it with a "
                         "capital letter, and if it is a variable, "
                         "assign it first");
    }

    // "score is {score}" -> StrCat({Value("score is "), v_score})
    std::string StringCode(const std::string& raw, int line,
                           const Ctx& ctx) {
        std::vector<std::string> parts;
        std::string literal;
        auto flush = [&]() {
            if (!literal.empty()) {
                parts.push_back("Value(\"" + CppEscape(literal) + "\")");
                literal.clear();
            }
        };
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 1 < raw.size()) {
                literal += Unescape(raw.substr(i, 2));
                ++i;
                continue;
            }
            if (raw[i] == '{') {
                std::size_t close = raw.find('}', i);
                if (close != std::string::npos) {
                    std::string inside =
                        Trim(raw.substr(i + 1, close - i - 1));
                    // {name} or {name.field}
                    std::size_t dot = inside.find('.');
                    std::string base = dot == std::string::npos
                                           ? inside
                                           : inside.substr(0, dot);
                    std::string field = dot == std::string::npos
                                            ? ""
                                            : inside.substr(dot + 1);
                    bool ok = !base.empty() && IsIdentStart(base[0]);
                    for (char c : base) ok = ok && IsIdentChar(c);
                    for (char c : field) ok = ok && IsIdentChar(c);
                    if (ok && (field.empty() || IsIdentStart(field[0]))) {
                        flush();
                        std::string code = ResolveIdent(base, line, ctx);
                        if (!field.empty())
                            code = "host_->GetField(" + code + ", \"" +
                                   CppEscape(field) + "\")";
                        parts.push_back(code);
                        i = close;
                        continue;
                    }
                }
            }
            literal += raw[i];
        }
        flush();
        if (parts.empty()) return "Value(\"\")";
        if (parts.size() == 1) return parts[0];
        std::string joined;
        for (const auto& part : parts) {
            if (!joined.empty()) joined += ", ";
            joined += part;
        }
        return "StrCat({" + joined + "})";
    }

    Parser MakeParser(const std::string& text, int line, const Ctx& ctx) {
        return Parser{*this, Tokenize(text, line), 0, line, ctx};
    }

    // ---------------------------------------------------------- sequences

    // End (exclusive) of the indented body starting at `begin`, whose
    // first line fixes the body indent. Errors on a missing body.
    std::size_t BodyRange(std::size_t begin, std::size_t end, int parent,
                          int header_line, int& body_indent) {
        if (begin >= end || lines_[begin].indent <= parent)
            FailAt(header_line,
                   "expected an indented block under this line");
        body_indent = lines_[begin].indent;
        std::size_t i = begin;
        while (i < end && lines_[i].indent > parent) ++i;
        return i;
    }

    void GenSequence(std::size_t& pos, std::size_t end, int indent,
                     const Ctx& ctx, std::string& out, int depth) {
        while (pos < end) {
            const Line& line = lines_[pos];
            if (line.indent < indent) return;
            if (line.indent > indent)
                FailAt(line.no, "unexpected indentation; this line is "
                                "indented more than the lines around it");
            GenStatement(pos, end, indent, ctx, out, depth);
        }
    }

    void GenBody(std::size_t& pos, std::size_t end, int parent_indent,
                 int header_line, const Ctx& ctx, std::string& out,
                 int depth) {
        int body_indent = 0;
        std::size_t body_end =
            BodyRange(pos, end, parent_indent, header_line, body_indent);
        Ctx inner = ctx;
        inner.top_level = false;
        GenSequence(pos, body_end, body_indent, inner, out, depth);
        if (pos < body_end)
            FailAt(lines_[pos].no,
                   "unexpected indentation; this line does not line up "
                   "with the block around it");
        pos = body_end;
    }

    std::string FirstWord(const Line& line) {
        std::string text = line.text;
        if (EndsWithHeaderColon(text)) text.pop_back();
        std::vector<Token> tokens = Tokenize(text, line.no);
        if (!tokens.empty() && tokens[0].kind == Token::Kind::Ident)
            return tokens[0].text;
        return "";
    }

    void GenStatement(std::size_t& pos, std::size_t end, int indent,
                      const Ctx& ctx, std::string& out, int depth) {
        const Line line = lines_[pos];
        const std::string word = FirstWord(line);
        const bool header = EndsWithHeaderColon(line.text);

        if (word == "otherwise")
            FailAt(line.no, "otherwise: is now written else:");
        if (word == "else")
            FailAt(line.no, "else: needs an if or when above it");

        if (header) {
            if (word == "do" || word == "on" || word == "kind") {
                if (!ctx.top_level)
                    FailAt(line.no, word +
                                        " belongs at the top level of "
                                        "the script, not inside a block");
                ++pos;
                if (word == "do") GenFunction(line, pos, end);
                else if (word == "on") GenHandler(line, pos, end);
                else GenKind(line, pos, end, out, depth);
                return;
            }
            ++pos;
            if (word == "if") {
                GenIf(line, pos, end, indent, ctx, out, depth, false);
            } else if (word == "when") {
                GenWhen(line, pos, end, indent, ctx, out, depth);
            } else if (word == "repeat") {
                GenRepeat(line, pos, end, indent, ctx, out, depth);
            } else if (word == "for") {
                GenForEach(line, pos, end, indent, ctx, out, depth);
            } else if (word == "while") {
                Parser parser = MakeParser(HeaderText(line), line.no, ctx);
                parser.ExpectIdent("while", "write: while condition:");
                std::string condition = parser.ParseCondition();
                parser.ExpectEnd("write: while condition:");
                out += LineDirective(line.no, depth);
                out += Pad(depth) + "while (" + condition + ") {\n";
                Ctx inner = ctx;
                ++inner.loop_depth;
                GenBody(pos, end, indent, line.no, inner, out, depth + 1);
                out += Pad(depth) + "}\n";
            } else {
                FailAt(line.no, "unsupported block '" + word +
                                    ":'; blocks are if / else / when / "
                                    "repeat / for each / while / do / on "
                                    "/ kind");
            }
            return;
        }

        ++pos;
        GenSimple(line, ctx, out, depth);
    }

    std::string HeaderText(const Line& line) {
        std::string text = line.text;
        if (EndsWithHeaderColon(text)) text.pop_back();
        return Trim(text);
    }

    void GenIf(const Line& line, std::size_t& pos, std::size_t end,
               int indent, const Ctx& ctx, std::string& out, int depth,
               bool else_if) {
        Parser parser = MakeParser(HeaderText(line), line.no, ctx);
        if (else_if) parser.ExpectIdent("else", "write: else if ...:");
        parser.ExpectIdent("if", "write: if condition:");
        std::string condition = parser.ParseCondition();
        parser.ExpectEnd("write: if condition:");
        out += LineDirective(line.no, depth);
        out += Pad(depth) + (else_if ? "else if (" : "if (") + condition +
               ") {\n";
        GenBody(pos, end, indent, line.no, ctx, out, depth + 1);
        out += Pad(depth) + "}";
        // else / else if at the same indent?
        if (pos < end && lines_[pos].indent == indent &&
            FirstWord(lines_[pos]) == "else") {
            const Line else_line = lines_[pos];
            if (!EndsWithHeaderColon(else_line.text))
                FailAt(else_line.no, "write else: with a colon");
            std::string text = HeaderText(else_line);
            Parser check = MakeParser(text, else_line.no, ctx);
            check.ExpectIdent("else", "write else:");
            if (check.AtEnd()) {
                ++pos;
                out += "\n" + LineDirective(else_line.no, depth);
                out += Pad(depth) + "else {\n";
                GenBody(pos, end, indent, else_line.no, ctx, out,
                        depth + 1);
                out += Pad(depth) + "}\n";
                return;
            }
            if (check.PeekIdent("if")) {
                ++pos;
                out += "\n";
                GenIf(else_line, pos, end, indent, ctx, out, depth, true);
                return;
            }
            FailAt(else_line.no, "write else: or else if condition:");
        }
        out += "\n";
    }

    void GenWhen(const Line& line, std::size_t& pos, std::size_t end,
                 int indent, const Ctx& ctx, std::string& out, int depth) {
        Parser parser = MakeParser(HeaderText(line), line.no, ctx);
        parser.ExpectIdent("when", "write: when state is:");
        Expr subject = parser.ParseExpr();
        parser.EatIdent("is");
        parser.ExpectEnd("write: when state is:");
        int case_indent = 0;
        std::size_t body_end =
            BodyRange(pos, end, indent, line.no, case_indent);
        std::string temp = "_when" + std::to_string(unique_++);
        out += LineDirective(line.no, depth);
        out += Pad(depth) + "{ Value " + temp + " = " + subject.code +
               ";\n";
        bool first = true;
        bool saw_else = false;
        while (pos < body_end) {
            const Line case_line = lines_[pos];
            if (case_line.indent != case_indent)
                FailAt(case_line.no,
                       "cases line up under when, like \"idle\":");
            const std::string word = FirstWord(case_line);
            if (word == "otherwise")
                FailAt(case_line.no, "otherwise: is now written else:");
            if (saw_else)
                FailAt(case_line.no, "else: is the last case in a when");
            if (!EndsWithHeaderColon(case_line.text))
                FailAt(case_line.no,
                       "a case ends with a colon, like \"idle\":");
            ++pos;
            std::string condition;
            if (word == "else") {
                Parser check =
                    MakeParser(HeaderText(case_line), case_line.no, ctx);
                check.ExpectIdent("else", "write else:");
                check.ExpectEnd("write else:");
                saw_else = true;
            } else {
                Parser cases =
                    MakeParser(HeaderText(case_line), case_line.no, ctx);
                while (true) {
                    Expr value = cases.ParseExpr();
                    std::string equal =
                        "Equal(" + temp + ", " + value.code + ")";
                    condition = condition.empty()
                                    ? equal
                                    : "(" + condition + " || " + equal + ")";
                    if (!cases.EatSymbol(",")) break;
                }
                cases.ExpectEnd("write a case like \"idle\":");
            }
            out += LineDirective(case_line.no, depth + 1);
            if (saw_else && condition.empty())
                out += Pad(depth + 1) + (first ? "if (true) {\n"
                                                : "else {\n");
            else
                out += Pad(depth + 1) +
                       (first ? "if (" : "else if (") + condition + ") {\n";
            first = false;
            GenBody(pos, body_end, case_indent, case_line.no, ctx, out,
                    depth + 2);
            out += Pad(depth + 1) + "}\n";
        }
        if (first)
            FailAt(line.no, "when needs at least one case under it");
        out += Pad(depth) + "}\n";
        pos = body_end;
    }

    void GenRepeat(const Line& line, std::size_t& pos, std::size_t end,
                   int indent, const Ctx& ctx, std::string& out,
                   int depth) {
        Parser parser = MakeParser(HeaderText(line), line.no, ctx);
        parser.ExpectIdent("repeat", "write: repeat 3 times: or repeat:");
        Ctx inner = ctx;
        ++inner.loop_depth;
        out += LineDirective(line.no, depth);
        if (parser.AtEnd()) {
            out += Pad(depth) + "while (true) {\n";
            GenBody(pos, end, indent, line.no, inner, out, depth + 1);
            out += Pad(depth) + "}\n";
            return;
        }
        Expr count = parser.ParseExpr();
        parser.ExpectIdent("times", "write: repeat 3 times:");
        parser.ExpectEnd("write: repeat 3 times:");
        std::string id = std::to_string(unique_++);
        out += Pad(depth) + "{ long long _repeat" + id +
               " = static_cast<long long>(NeedNumber(" + count.code +
               ", " + std::to_string(line.no) + ", \"repeat\"));\n";
        out += Pad(depth + 1) + "for (long long _i" + id + " = 0; _i" +
               id + " < _repeat" + id + "; ++_i" + id + ") {\n";
        GenBody(pos, end, indent, line.no, inner, out, depth + 2);
        out += Pad(depth + 1) + "} }\n";
    }

    void GenForEach(const Line& line, std::size_t& pos, std::size_t end,
                    int indent, const Ctx& ctx, std::string& out,
                    int depth) {
        Parser parser = MakeParser(HeaderText(line), line.no, ctx);
        parser.ExpectIdent("for", "write: for each enemy in enemies:");
        parser.ExpectIdent("each", "write: for each enemy in enemies:");
        const Token* var = parser.Peek();
        if (!var || var->kind != Token::Kind::Ident ||
            IsReserved(var->text) || IsCapitalized(var->text))
            FailAt(line.no, "write: for each enemy in enemies:");
        std::string name = parser.Take().text;
        if (fixed_.count(name) != 0)
            FailAt(line.no, "'" + name + "' is fixed and cannot change");
        parser.ExpectIdent("in", "write: for each enemy in enemies:");
        Expr list = parser.ParseExpr();
        parser.ExpectEnd("write: for each enemy in enemies:");
        std::string target;
        auto local = ctx.locals.find(name);
        if (local != ctx.locals.end()) target = local->second;
        else if (members_.count(name) != 0) target = "v_" + name;
        else
            FailAt(line.no, "unknown name '" + name + "'");
        std::string id = std::to_string(unique_++);
        out += LineDirective(line.no, depth);
        out += Pad(depth) + "{ Value _list" + id + " = " + list.code +
               "; auto _items" + id + " = _list" + id + ".Items();\n";
        out += Pad(depth + 1) + "for (auto&& _item" + id + " : _items" +
               id + ") { " + target + " = _item" + id + ";\n";
        Ctx inner = ctx;
        ++inner.loop_depth;
        GenBody(pos, end, indent, line.no, inner, out, depth + 2);
        out += Pad(depth + 1) + "} }\n";
    }

    // Body of a do/on: pre-scan locals, generate into a fresh buffer.
    std::string GenCallableBody(
        const Line& header, std::size_t& pos, std::size_t end, Ctx ctx,
        const std::vector<std::string>& param_codes = {}) {
        int body_indent = 0;
        std::size_t body_end =
            BodyRange(pos, end, 0, header.no, body_indent);
        std::vector<std::string> locals = ScanLocals(pos, body_end, ctx);
        for (const auto& name : locals) ctx.locals[name] = "v_" + name;
        ctx.top_level = false;
        ctx.in_function = true;
        std::string out;
        for (const auto& param : param_codes)
            out += Pad(2) + "(void)" + param + ";\n";
        for (const auto& name : locals)
            out += Pad(2) + "Value v_" + name + ";\n";
        GenSequence(pos, body_end, body_indent, ctx, out, 2);
        if (pos < body_end)
            FailAt(lines_[pos].no,
                   "unexpected indentation; this line does not line up "
                   "with the block around it");
        pos = body_end;
        return out;
    }

    void GenFunction(const Line& line, std::size_t& pos, std::size_t end) {
        std::string text = HeaderText(line);
        std::vector<Token> tokens = Tokenize(text, line.no);
        const std::string name = tokens[1].text; // checked in prescan
        const std::vector<std::string>& params = functions_.at(name);
        Ctx ctx;
        ctx.return_value = true;
        std::string signature;
        for (const auto& param : params) {
            ctx.locals[param] = "a_" + param;
            if (!signature.empty()) signature += ", ";
            signature += "Value a_" + param;
        }
        std::vector<std::string> param_codes;
        for (const auto& param : params) param_codes.push_back("a_" + param);
        std::string body = GenCallableBody(line, pos, end, ctx, param_codes);
        functions_body_ += "\n    Value Fn_" + name + "(" + signature +
                           ") {\n";
        functions_body_ += body;
        functions_body_ += Pad(2) + "return Value{};\n    }\n";
    }

    void GenHandler(const Line& line, std::size_t& pos, std::size_t end) {
        Ctx empty_ctx;
        Parser parser = MakeParser(HeaderText(line), line.no, empty_ctx);
        parser.ExpectIdent("on", "write: on start: / on update: / "
                                 "on hit other: / on died:");
        // Event name: one or more words (on game over:), optionally
        // with one argument: on hit(amount):
        std::vector<std::string> words;
        while (parser.Peek() &&
               parser.Peek()->kind == Token::Kind::Ident)
            words.push_back(parser.Take().text);
        if (words.empty())
            FailAt(line.no, "write: on start: / on update: / "
                            "on hit other: / on died:");
        std::string arg;
        bool has_arg = false;
        if (parser.EatSymbol("(")) {
            const Token* tok = parser.Peek();
            if (tok && tok->kind == Token::Kind::Ident) {
                arg = parser.Take().text;
                has_arg = true;
                if (IsReserved(arg) || IsCapitalized(arg))
                    FailAt(line.no,
                           "the event value is a plain name, like "
                           "on hit(amount):");
            }
            parser.ExpectSymbol(")", "write: on hit(amount):");
        }
        parser.ExpectEnd("write: on start: / on hit other: / "
                         "on hit(amount):");

        std::string event;
        for (const auto& word : words) {
            if (!event.empty()) event += " ";
            event += word;
        }
        const bool special =
            words.size() == 1 &&
            (words[0] == "start" || words[0] == "update");
        const bool hit_leave =
            words.size() == 2 &&
            (words[0] == "hit" || words[0] == "leave") &&
            words[1] == "other" && !has_arg;
        if ((special || hit_leave) && has_arg)
            FailAt(line.no, "on " + event + ": takes no (value)");
        if (!handlers_.insert(event).second)
            FailAt(line.no, "there are already two on " + event +
                                ": blocks");

        Ctx ctx;
        std::string param_code = "Value";
        if (hit_leave) {
            ctx.locals["other"] = "v_other";
            param_code = "Value v_other";
        } else if (has_arg) {
            ctx.locals[arg] = "v_" + arg;
            param_code = "Value v_" + arg;
        }
        std::vector<std::string> param_codes;
        if (hit_leave) param_codes.push_back("v_other");
        else if (has_arg) param_codes.push_back("v_" + arg);
        std::string body = GenCallableBody(line, pos, end, ctx, param_codes);

        if (special || hit_leave) {
            std::string method = words[0] == "start"    ? "OnStart"
                                 : words[0] == "update" ? "OnUpdate"
                                 : words[0] == "hit"    ? "OnHit"
                                                        : "OnLeave";
            handlers_body_ += "\n    void " + method + "(" +
                              (hit_leave ? param_code : "") +
                              ") override {\n";
            handlers_body_ += body;
            handlers_body_ += "    }\n";
        } else {
            events_body_ += LineDirective(line.no, 2);
            events_body_ += Pad(2) + "events_[\"" + CppEscape(event) +
                            "\"] = [this](" + param_code + ") {\n";
            events_body_ += body;
            events_body_ += Pad(2) + "};\n";
        }
    }

    void GenKind(const Line& line, std::size_t& pos, std::size_t end,
                 std::string& out, int depth) {
        Ctx empty_ctx;
        Parser parser = MakeParser(HeaderText(line), line.no, empty_ctx);
        parser.ExpectIdent("kind", "write: kind Enemy: or "
                                   "kind Boss is Enemy:");
        const Token* name_tok = parser.Peek();
        if (!name_tok || name_tok->kind != Token::Kind::Ident)
            FailAt(line.no, "write: kind Enemy: or kind Boss is Enemy:");
        std::string name = parser.Take().text;
        std::string parent;
        if (parser.EatIdent("is")) {
            const Token* parent_tok = parser.Peek();
            if (!parent_tok || parent_tok->kind != Token::Kind::Ident)
                FailAt(line.no, "write: kind Boss is Enemy:");
            parent = parser.Take().text;
        }
        parser.ExpectEnd("write: kind Enemy: or kind Boss is Enemy:");
        // Body: default assignments. The host has no defaults table in
        // this slice, so they are validated and recorded as a comment;
        // RegisterKind is the runtime effect.
        int body_indent = 0;
        std::size_t body_end = BodyRange(pos, end, 0, line.no, body_indent);
        std::string defaults;
        Ctx ctx;
        while (pos < body_end) {
            const Line item = lines_[pos++];
            if (item.indent != body_indent ||
                EndsWithHeaderColon(item.text))
                FailAt(item.no, "a kind holds plain assignments, like "
                                "health = 10");
            Parser assign = MakeParser(item.text, item.no, ctx);
            const Token* field = assign.Peek();
            if (!field || field->kind != Token::Kind::Ident)
                FailAt(item.no, "a kind holds plain assignments, like "
                                "health = 10");
            std::string field_name = assign.Take().text;
            assign.ExpectSymbol("=", "a kind holds plain assignments, "
                                     "like health = 10");
            Expr value = assign.ParseExpr();
            assign.ExpectEnd("a kind holds plain assignments, like "
                             "health = 10");
            if (!defaults.empty()) defaults += ", ";
            defaults += field_name + " = " + value.code;
        }
        out += LineDirective(line.no, depth);
        out += Pad(depth) + "// kind " + name +
               (parent.empty() ? "" : " is " + parent) + " (" + defaults +
               ")\n";
        out += Pad(depth) + "if (host_) host_->RegisterKind(\"" +
               CppEscape(name) + "\", \"" + CppEscape(parent) + "\");\n";
    }

    // ------------------------------------------------------ simple lines

    struct Target {
        bool is_field = false;
        std::string var_code;  // when !is_field
        std::string base_code; // when is_field
        std::string field;
        std::string name; // plain variable name, if any
    };

    // ident / ident.field / ident.field.field as an assignment or
    // add/take target. Returns false when the line is not that shape.
    bool TryParseTarget(Parser& parser, const Ctx& ctx, Target& target) {
        const Token* first = parser.Peek();
        if (!first || first->kind != Token::Kind::Ident) return false;
        std::string base_name = parser.Take().text;
        std::vector<std::string> fields;
        while (parser.PeekSymbol(".") && parser.Peek(1) &&
               parser.Peek(1)->kind == Token::Kind::Ident) {
            parser.Take();
            fields.push_back(parser.Take().text);
        }
        if (fields.empty()) {
            if (IsCapitalized(base_name) &&
                ctx.locals.count(base_name) == 0 &&
                members_.count(base_name) == 0)
                FailAt(parser.line,
                       "'" + base_name +
                           "' is a scene object; write " + base_name +
                           ".field = ... to change something on it");
            if (base_name == "self" || base_name == "parent" ||
                base_name == "children")
                FailAt(parser.line, "write " + base_name +
                                        ".field = ... to change "
                                        "something on it");
            if (fixed_.count(base_name) != 0)
                FailAt(parser.line, "'" + base_name +
                                        "' is fixed and cannot change");
            auto local = ctx.locals.find(base_name);
            if (local != ctx.locals.end()) target.var_code = local->second;
            else if (members_.count(base_name) != 0)
                target.var_code = "v_" + base_name;
            else
                FailAt(parser.line,
                       "unknown name '" + base_name +
                           "'; assign it first, like " + base_name +
                           " = 0");
            target.name = base_name;
            return true;
        }
        std::string base = ResolveIdent(base_name, parser.line, ctx);
        for (std::size_t i = 0; i + 1 < fields.size(); ++i)
            base = "host_->GetField(" + base + ", \"" +
                   CppEscape(fields[i]) + "\")";
        target.is_field = true;
        target.base_code = base;
        target.field = fields.back();
        return true;
    }

    void GenSimple(const Line& line, const Ctx& ctx, std::string& out,
                   int depth) {
        Parser parser = MakeParser(line.text, line.no, ctx);
        const Token* first = parser.Peek();
        const std::string word =
            first && first->kind == Token::Kind::Ident ? first->text : "";
        auto emit = [&](const std::string& code) {
            out += LineDirective(line.no, depth);
            out += Pad(depth) + code + "\n";
        };
        auto line_arg = std::to_string(line.no);

        if (word == "import") {
            if (!ctx.top_level)
                FailAt(line.no, "import belongs at the top level");
            parser.Take();
            const Token* file = parser.Peek();
            if (!file || file->kind != Token::Kind::String)
                FailAt(line.no, "write: import \"enemy.omni\"");
            std::string path = Unescape(parser.Take().text);
            parser.ExpectEnd("write: import \"enemy.omni\"");
            imports.push_back(path);
            emit("// import \"" + CppEscape(path) +
                 "\" (recorded; not merged in this slice)");
            return;
        }

        if (word == "show" || word == "fixed") {
            if (!ctx.top_level)
                FailAt(line.no, word +
                                    " belongs at the top level of the "
                                    "script");
            parser.Take();
            const Token* name_tok = parser.Peek();
            if (!name_tok || name_tok->kind != Token::Kind::Ident ||
                IsReserved(name_tok->text) ||
                IsCapitalized(name_tok->text))
                FailAt(line.no, "write: " + word + " speed = 5");
            std::string name = parser.Take().text;
            parser.ExpectSymbol("=", "write: " + word + " speed = 5");
            Expr value = parser.ParseExpr();
            parser.ExpectEnd("write: " + word + " speed = 5");
            emit("v_" + name + " = " + value.code + ";");
            if (word == "show")
                emit("if (host_) host_->Expose(owner_, \"" +
                     CppEscape(name) + "\", &v_" + name + ");");
            return;
        }

        if (word == "add" || word == "take") {
            parser.Take();
            Expr amount = parser.ParseExpr();
            parser.ExpectIdent(word == "add" ? "to" : "from",
                               word == "add" ? "write: add 1 to score"
                                             : "write: take 1 from health");
            Target target;
            if (!TryParseTarget(parser, ctx, target))
                FailAt(line.no, word == "add" ? "write: add 1 to score"
                                              : "write: take 1 from health");
            parser.ExpectEnd("nothing comes after the target");
            std::string id = std::to_string(unique_++);
            if (word == "take") {
                if (!target.is_field) {
                    emit(target.var_code + " = Sub(" + target.var_code +
                         ", " + amount.code + ", " + line_arg + ");");
                } else {
                    emit("{ Value _obj" + id + " = " + target.base_code +
                         "; host_->SetField(_obj" + id + ", \"" +
                         CppEscape(target.field) +
                         "\", Sub(host_->GetField(_obj" + id + ", \"" +
                         CppEscape(target.field) + "\"), " + amount.code +
                         ", " + line_arg + ")); }");
                }
                return;
            }
            // add: numbers/strings add up; adding to a list (or to a
            // nothing that is becoming a list, or adding an object /
            // values / list) appends.
            std::string slot =
                target.is_field ? "_cur" + id : target.var_code;
            std::string code = "{ ";
            if (target.is_field)
                code += "Value _obj" + id + " = " + target.base_code +
                        "; Value _cur" + id + " = host_->GetField(_obj" +
                        id + ", \"" + CppEscape(target.field) + "\"); ";
            code += "Value _add" + id + " = " + amount.code + "; ";
            code += "if (" + slot +
                    ".GetKind() == Value::Kind::List || " + slot +
                    ".GetKind() == Value::Kind::Nothing || _add" + id +
                    ".GetKind() == Value::Kind::Object || _add" + id +
                    ".GetKind() == Value::Kind::Values || _add" + id +
                    ".GetKind() == Value::Kind::List) Append(" + slot +
                    ", _add" + id + "); else " + slot + " = Add(" + slot +
                    ", _add" + id + ", " + line_arg + "); ";
            if (target.is_field)
                code += "host_->SetField(_obj" + id + ", \"" +
                        CppEscape(target.field) + "\", _cur" + id + "); ";
            code += "}";
            emit(code);
            return;
        }

        if (word == "log") {
            parser.Take();
            if (parser.AtEnd()) FailAt(line.no, "write: log \"hello\"");
            Expr value = parser.ParseExpr();
            parser.ExpectEnd("write: log \"hello\"");
            emit("host_->Log(ToString(" + value.code + "));");
            return;
        }

        if (word == "send") {
            parser.Take();
            const Token* event_tok = parser.Peek();
            std::string event;
            if (event_tok && event_tok->kind == Token::Kind::String)
                event = Unescape(parser.Take().text);
            else if (event_tok && event_tok->kind == Token::Kind::Ident)
                event = parser.Take().text;
            else
                FailAt(line.no, "write: send \"died\" or "
                                "send \"hit\" with 10");
            std::string value = "Value{}";
            if (parser.EatIdent("with")) value = parser.ParseExpr().code;
            parser.ExpectEnd("write: send \"hit\" with 10");
            emit("host_->Send(\"" + CppEscape(event) + "\", " + value +
                 ");");
            return;
        }

        if (word == "move" || word == "push" || word == "turn" ||
            word == "make" || word == "play" || word == "create" ||
            word == "delete" || word == "wait") {
            GenVerb(word, parser, ctx, emit);
            return;
        }

        if (word == "stop") {
            parser.Take();
            parser.ExpectIdent("repeating", "write: stop repeating");
            parser.ExpectEnd("write: stop repeating");
            if (ctx.loop_depth == 0)
                FailAt(line.no, "stop repeating only works inside a "
                                "repeat / for each / while block");
            emit("break;");
            return;
        }
        if (word == "skip") {
            parser.Take();
            parser.ExpectIdent("this", "write: skip this time");
            parser.ExpectIdent("time", "write: skip this time");
            parser.ExpectEnd("write: skip this time");
            if (ctx.loop_depth == 0)
                FailAt(line.no, "skip this time only works inside a "
                                "repeat / for each / while block");
            emit("continue;");
            return;
        }
        if (word == "return") {
            parser.Take();
            if (parser.AtEnd()) {
                emit(ctx.return_value ? "return Value{};" : "return;");
                return;
            }
            if (!ctx.return_value)
                FailAt(line.no, "return with a value only works inside "
                                "a do function");
            Expr value = parser.ParseExpr();
            parser.ExpectEnd("write: return health");
            emit("return " + value.code + ";");
            return;
        }

        // Assignment: name = expr / object.field = expr. The shape is
        // ident (.field)* = ...; anything else is a call statement.
        {
            std::size_t look = 0;
            bool assignment = false;
            if (parser.Peek() &&
                parser.Peek()->kind == Token::Kind::Ident) {
                look = 1;
                while (parser.PeekSymbol(".", look) && parser.Peek(look + 1) &&
                       parser.Peek(look + 1)->kind == Token::Kind::Ident)
                    look += 2;
                assignment = parser.PeekSymbol("=", look);
            }
            if (assignment) {
                Target target;
                TryParseTarget(parser, ctx, target);
                parser.ExpectSymbol("=", "write: name = value");
                Expr value = parser.ParseExpr();
                parser.ExpectEnd("nothing comes after the value");
                if (target.is_field)
                    emit("host_->SetField(" + target.base_code + ", \"" +
                         CppEscape(target.field) + "\", " + value.code +
                         ");");
                else
                    emit(target.var_code + " = " + value.code + ";");
                return;
            }
        }

        // Expression statement: only a call does anything.
        Expr expr = parser.ParseExpr();
        parser.ExpectEnd("this line has extra words at the end");
        if (!expr.is_call)
            FailAt(line.no, "this line does not do anything; assign it, "
                            "log it, or call a function");
        emit(expr.code + ";");
    }

    template <typename Emit>
    void GenVerb(const std::string& word, Parser& parser, const Ctx& ctx,
                 Emit& emit) {
        const int line = parser.line;
        auto line_arg = std::to_string(line);
        parser.Take(); // the verb

        auto direction_vector = [](const std::string& direction,
                                   const std::string& amount) {
            // forward is -Z (the host facing default); push follows
            // the object's facing instead, through host_->Push.
            if (direction == "forward") return "0, 0, -(" + amount + ")";
            if (direction == "back") return "0, 0, (" + amount + ")";
            if (direction == "left") return "-(" + amount + "), 0, 0";
            if (direction == "right") return "(" + amount + "), 0, 0";
            if (direction == "up") return "0, (" + amount + "), 0";
            return "0, -(" + amount + "), 0"; // down
        };
        auto is_direction = [](const std::string& name) {
            return name == "forward" || name == "back" ||
                   name == "left" || name == "right" || name == "up" ||
                   name == "down";
        };

        if (word == "wait") {
            Expr amount = parser.ParseExpr();
            if (!parser.EatIdent("second")) parser.EatIdent("seconds");
            parser.ExpectEnd("write: wait 1 second");
            emit("host_->Wait(NeedNumber(" + amount.code + ", " +
                 line_arg + ", \"wait\"));");
            return;
        }
        if (word == "delete") {
            Expr object = parser.ParseExpr();
            parser.ExpectEnd("write: delete self");
            emit("host_->Delete(" + object.code + ");");
            return;
        }
        if (word == "create") {
            const Token* kind_tok = parser.Peek();
            std::string kind;
            if (kind_tok && kind_tok->kind == Token::Kind::String)
                kind = Unescape(parser.Take().text);
            else if (kind_tok && kind_tok->kind == Token::Kind::Ident)
                kind = parser.Take().text;
            else
                FailAt(line, "write: create enemy at door");
            std::string at = "host_->Object(owner_)";
            if (parser.EatIdent("at")) {
                // A bare lowercase place (door) is a scene object
                // here, matching create enemy at door.
                const Token* place = parser.Peek();
                if (place && place->kind == Token::Kind::Ident &&
                    parser.AtEnd() == false && parser.pos + 1 ==
                                                   parser.tokens.size() &&
                    !IsVariable(place->text, ctx) &&
                    place->text != "self" && place->text != "parent")
                    at = "host_->Object(\"" +
                         CppEscape(parser.Take().text) + "\")";
                else
                    at = parser.ParseExpr().code;
            }
            parser.ExpectEnd("write: create enemy at door");
            emit("host_->Create(\"" + CppEscape(kind) + "\", " + at +
                 ");");
            return;
        }
        if (word == "play") {
            if (parser.EatIdent("sound")) {
                Expr reference = parser.ParseExpr();
                parser.ExpectEnd("write: play sound \"hit.wav\"");
                emit("host_->PlaySound(" + reference.code + ", " +
                     std::to_string(line) + ");");
                return;
            }
            parser.ExpectIdent("animation",
                               "write: play animation \"run\" on Player");
            const Token* name_tok = parser.Peek();
            std::string animation;
            if (name_tok && name_tok->kind == Token::Kind::String)
                animation = Unescape(parser.Take().text);
            else if (name_tok && name_tok->kind == Token::Kind::Ident)
                animation = parser.Take().text;
            else
                FailAt(line, "write: play animation \"run\" on Player");
            parser.ExpectIdent("on",
                               "write: play animation \"run\" on Player");
            Expr object = parser.ParsePostfix();
            parser.ExpectEnd("write: play animation \"run\" on Player");
            emit("host_->PlayAnimation(" + object.code + ", \"" +
                 CppEscape(animation) + "\");");
            return;
        }
        if (word == "make") {
            Expr object = parser.ParsePostfix();
            bool visible = false;
            if (parser.EatIdent("visible")) visible = true;
            else if (parser.EatIdent("invisible")) visible = false;
            else FailAt(line, "write: make Player visible / invisible");
            parser.ExpectEnd("write: make Player visible / invisible");
            emit("host_->SetVisible(" + object.code + ", " +
                 (visible ? "true" : "false") + ");");
            return;
        }
        if (word == "turn") {
            Expr object = parser.ParsePostfix();
            parser.ExpectIdent("by", "write: turn Player by 90 degrees");
            Expr amount = parser.ParseExpr();
            parser.EatIdent("degrees");
            parser.ExpectEnd("write: turn Player by 90 degrees");
            emit("host_->Turn(" + object.code + ", " + amount.code +
                 ");");
            return;
        }
        if (word == "push") {
            // push Player forward by N  |  push forward by N (self)
            std::string object = "host_->Object(owner_)";
            const Token* next = parser.Peek();
            if (!(next && next->kind == Token::Kind::Ident &&
                  next->text == "forward" && parser.PeekIdent("by", 1)))
                object = parser.ParsePostfix().code;
            parser.ExpectIdent("forward",
                               "write: push Player forward by 5");
            parser.ExpectIdent("by", "write: push Player forward by 5");
            Expr amount = parser.ParseExpr();
            parser.ExpectEnd("write: push Player forward by 5");
            emit("host_->Push(" + object + ", " + amount.code + ");");
            return;
        }
        // move
        const Token* next = parser.Peek();
        if (next && next->kind == Token::Kind::Ident &&
            is_direction(next->text) && parser.PeekIdent("by", 1)) {
            std::string direction = parser.Take().text;
            parser.Take(); // by
            Expr amount = parser.ParseExpr();
            parser.ExpectEnd("write: move forward by speed");
            std::string number = "NeedNumber(" + amount.code + ", " +
                                 line_arg + ", \"move\")";
            emit("host_->MoveBy(host_->Object(owner_), " +
                 direction_vector(direction, number) + ");");
            return;
        }
        Expr object = parser.ParsePostfix();
        const Token* after = parser.Peek();
        if (after && after->kind == Token::Kind::Ident &&
            is_direction(after->text)) {
            std::string direction = parser.Take().text;
            parser.ExpectIdent("by", "write: move Player up by 1");
            Expr amount = parser.ParseExpr();
            parser.ExpectEnd("write: move Player up by 1");
            std::string number = "NeedNumber(" + amount.code + ", " +
                                 line_arg + ", \"move\")";
            emit("host_->MoveBy(" + object.code + ", " +
                 direction_vector(direction, number) + ");");
            return;
        }
        parser.ExpectIdent("to",
                           "write: move Player to x 1, y 2, z 3 or "
                           "move forward by speed");
        std::map<std::string, std::string> parts;
        while (true) {
            const Token* axis = parser.Peek();
            if (!axis || axis->kind != Token::Kind::Ident ||
                (axis->text != "x" && axis->text != "y" &&
                 axis->text != "z"))
                FailAt(line, "write: move Player to x 1, y 2, z 3");
            std::string name = parser.Take().text;
            if (parts.count(name) != 0)
                FailAt(line, "'" + name + "' is listed twice");
            parts[name] = parser.ParseExpr().code;
            if (!parser.EatSymbol(",")) break;
        }
        parser.ExpectEnd("write: move Player to x 1, y 2, z 3");
        std::string id = std::to_string(unique_++);
        auto part = [&](const char* axis) {
            auto it = parts.find(axis);
            if (it != parts.end()) return it->second;
            return std::string("host_->GetField(host_->Position(_obj") +
                   id + "), \"" + axis + "\")";
        };
        emit("{ Value _obj" + id + " = " + object.code +
             "; host_->MoveTo(_obj" + id + ", " + part("x") + ", " +
             part("y") + ", " + part("z") + "); }");
    }
};

} // namespace

TranspileResult TranspileOmni(const std::string& source,
                              const std::string& source_name,
                              const std::string& stem) {
    TranspileResult result;
    try {
        Transpiler transpiler(SplitLines(source), source_name, stem);
        result.cpp = transpiler.Run();
        result.imports = transpiler.imports;
        result.success = true;
    } catch (const OmniError& error) {
        result.success = false;
        result.error = error.what();
        result.error_line = error.line;
    }
    return result;
}

} // namespace roe::omni

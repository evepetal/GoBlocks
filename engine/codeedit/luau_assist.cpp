#include "luau_assist.hpp"

#include <Luau/Ast.h>
#include <Luau/Lexer.h>
#include <Luau/Parser.h>

#include <algorithm>
#include <cctype>
#include <set>

#include "engine/core/instance.hpp"
#include "engine/core/reflection.hpp"

namespace goblocks::codeedit {

namespace {

Pos to_pos(const Luau::Position& p) { return Pos{int(p.line), int(p.column)}; }

bool is_word(unsigned char c) { return c == '_' || c >= 0x80 || std::isalnum(c); }

bool is_identifier(std::string_view s) {
    if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return is_word(c); });
}

constexpr const char* kKeywords[] = {"and", "break", "continue", "do", "else", "elseif", "end", "false",
                                     "for", "function", "if", "in", "local", "nil", "not", "or",
                                     "repeat", "return", "then", "true", "until", "while"};

TokenKind kind_of(const Luau::Lexeme& l) {
    using L = Luau::Lexeme;
    if (l.type >= L::Reserved_BEGIN && l.type < L::Reserved_END) return TokenKind::Keyword;
    switch (l.type) {
    case L::Name: {
        std::string_view n = l.name;
        if (n == "continue") return TokenKind::Keyword;  // a keyword only where a statement starts, but always one in practice
        if (n == "self" || Reflection::get().find_global(n)) return TokenKind::Builtin;
        return TokenKind::Text;
    }
    case L::Number: return TokenKind::Number;
    case L::QuotedString: case L::RawString: case L::BrokenString:
    case L::InterpStringBegin: case L::InterpStringMid: case L::InterpStringEnd: case L::InterpStringSimple:
        return TokenKind::String;
    case L::Comment: case L::BlockComment: case L::BrokenComment: return TokenKind::Comment;
    case L::Attribute: case L::AttributeOpen: return TokenKind::Keyword;
    case L::BrokenUnicode: case L::BrokenInterpDoubleBrace: case L::Error: return TokenKind::Error;
    default: return TokenKind::Operator;  // single characters, ==, .., ->, += and the rest
    }
}

// The type a property shows beside its completion, as scripts see it.
std::string type_text(const api::PropInfo& p) {
    using T = api::ValueType;
    switch (p.type) {
    case T::Bool: return "boolean";
    case T::Int: case T::Float: case T::Double: return "number";
    case T::String: case T::Source: case T::Content: return "string";
    case T::Ref: return p.type_arg;
    case T::Enum: return std::string("Enum.") + p.type_arg;
    case T::BrickColor: return "BrickColor";
    case T::CFrame: return "CFrame";
    case T::Color3: return "Color3";
    case T::ColorSequence: return "ColorSequence";
    case T::Faces: return "Faces";
    case T::NumberRange: return "NumberRange";
    case T::NumberSequence: return "NumberSequence";
    case T::PhysicalProperties: return "PhysicalProperties";
    case T::Rect: return "Rect";
    case T::UDim: return "UDim";
    case T::UDim2: return "UDim2";
    case T::Vector2: return "Vector2";
    case T::Vector3: return "Vector3";
    }
    return "";
}

// Finds names a script makes global itself (`x = 1`, `function f() end`),
// and every use of a global, so unknown ones can be reported.
struct GlobalUses : Luau::AstVisitor {
    std::set<std::string, std::less<>> assigned;
    std::vector<Luau::AstExprGlobal*> uses;

    bool visit(Luau::AstExprGlobal* node) override {
        uses.push_back(node);
        return true;
    }
    bool visit(Luau::AstStatAssign* node) override {
        for (Luau::AstExpr* v : node->vars)
            if (auto* g = v->as<Luau::AstExprGlobal>()) assigned.insert(g->name.value);
        return true;
    }
    bool visit(Luau::AstStatFunction* node) override {
        if (auto* g = node->name->as<Luau::AstExprGlobal>()) assigned.insert(g->name.value);
        return true;
    }
};

// ---- Completion helpers ----

bool starts_with_ci(std::string_view s, std::string_view prefix) {
    if (prefix.size() > s.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    return true;
}

// What the code before a `.` or `:` refers to, as far as can be told
// without running it.
struct Target {
    enum class What { Nothing, Object, EnumList, EnumType, Library } what = What::Nothing;
    const Instance* inst = nullptr;     // a real object in the open place, when known
    const api::ClassInfo* cls = nullptr;
    std::string name;                   // the enum or library name
};

const Instance* place_root(const Instance* script) {
    if (!script) return nullptr;
    while (script->parent()) script = script->parent();
    return script->is_a("DataModel") ? script : nullptr;
}

const Instance* child_of_class(const Instance* parent, std::string_view cls) {
    if (!parent) return nullptr;
    for (auto& c : parent->children())
        if (c->class_name() == cls) return c.get();
    return nullptr;
}

Target object(const Instance* inst, const api::ClassInfo* cls) {
    Target t;
    t.what = cls ? Target::What::Object : Target::What::Nothing;
    t.inst = inst;
    t.cls = cls;
    return t;
}

Target object(const Instance* inst) { return inst ? object(inst, &inst->class_info()) : Target{}; }

Target root_target(std::string_view name, const Instance* script) {
    const Reflection& r = Reflection::get();
    const Instance* game = place_root(script);
    if (name == "game") return game ? object(game) : object(nullptr, r.find_class("DataModel"));
    if (name == "workspace") {
        const Instance* ws = child_of_class(game, "Workspace");
        return ws ? object(ws) : object(nullptr, r.find_class("Workspace"));
    }
    if (name == "script") return object(script);
    Target t;
    if (name == "Enum") {
        t.what = Target::What::EnumList;
    } else if (const api::GlobalInfo* g = r.find_global(name); g && g->kind == api::GlobalKind::Library) {
        t.what = Target::What::Library;
        t.name = name;
    }
    return t;
}

// `.name` after a target.
Target field(const Target& t, std::string_view name) {
    const Reflection& r = Reflection::get();
    if (t.what == Target::What::EnumList && r.find_enum(name)) {
        Target e;
        e.what = Target::What::EnumType;
        e.name = name;
        return e;
    }
    if (t.what != Target::What::Object) return {};
    if (t.inst)
        if (const Instance* c = t.inst->find_first_child(name)) return object(c);
    if (const api::PropInfo* p = r.find_property(*t.cls, name); p && p->type == api::ValueType::Ref) {
        // script.Parent: follow the real reference when there is one.
        if (t.inst) {
            const Value v = t.inst->get(name, Access::Engine);
            if (const auto* ref = std::get_if<InstanceRef>(&v); ref && ref->get()) return object(ref->get());
        }
        return object(nullptr, r.find_class(p->type_arg));
    }
    // game.Lighting and the like: a service reached by its class name.
    if (r.is_a(*t.cls, "DataModel"))
        if (const api::ClassInfo* s = r.find_class(name); s && (s->flags & api::Service))
            return object(child_of_class(t.inst, name), s);
    return {};
}

// `:Method("arg")` after a target, for the few methods whose result the
// argument names.
Target call(const Target& t, std::string_view method, std::string_view arg) {
    if (t.what != Target::What::Object) return {};
    if (method == "GetService" || method == "FindService") {
        const api::ClassInfo* s = Reflection::get().find_class(arg);
        if (!s || !(s->flags & api::Service)) return {};
        return object(child_of_class(t.inst, arg), s);
    }
    if ((method == "FindFirstChild" || method == "WaitForChild") && t.inst)
        return object(t.inst->find_first_child(arg));
    return {};
}

// Reads the expression that ends just before `end` in `line`, from right to
// left, and works out what it refers to. Understands names joined by `.`,
// and `:Method("text")` calls; anything else gives Nothing.
Target resolve_before(std::string_view line, size_t end, const Instance* script) {
    struct Step {
        std::string name;
        bool is_call = false;
        std::string arg;
    };
    std::vector<Step> steps;  // collected right to left
    size_t p = end;
    while (true) {
        Step s;
        if (p > 0 && line[p - 1] == ')') {
            // ("text") : a call with one string argument
            size_t close = p - 1;
            if (close < 2 || (line[close - 1] != '"' && line[close - 1] != '\'')) return {};
            const char quote = line[close - 1];
            size_t open = line.rfind(quote, close - 2);
            if (open == std::string_view::npos || open == 0 || line[open - 1] != '(') return {};
            s.is_call = true;
            s.arg = std::string(line.substr(open + 1, close - 1 - open - 1));
            p = open - 1;
        }
        size_t b = p;
        while (b > 0 && is_word(line[b - 1])) --b;
        if (b == p) return {};
        s.name = std::string(line.substr(b, p - b));
        steps.push_back(s);
        if (b > 0 && (line[b - 1] == '.' || line[b - 1] == ':')) {
            if (s.is_call && line[b - 1] != ':') return {};
            p = b - 1;
            continue;
        }
        if (s.is_call) return {};  // a plain function call at the start: unknown result
        break;
    }
    Target t = root_target(steps.back().name, script);
    for (auto it = steps.rbegin() + 1; it != steps.rend() && t.what != Target::What::Nothing; ++it)
        t = it->is_call ? call(t, it->name, it->arg) : field(t, it->name);
    return t;
}

void add(std::vector<Completion>& out, std::string text, Completion::Kind kind, std::string detail = {}) {
    out.push_back(Completion{std::move(text), kind, std::move(detail)});
}

std::vector<Completion> members(const Target& t) {
    const Reflection& r = Reflection::get();
    std::vector<Completion> out;
    switch (t.what) {
    case Target::What::Nothing: break;
    case Target::What::EnumList:
        for (const api::EnumInfo& e : r.enums()) add(out, e.name, Completion::Kind::Enum);
        break;
    case Target::What::EnumType:
        if (const api::EnumInfo* e = r.find_enum(t.name))
            for (int i = 0; i < e->count; ++i)
                add(out, e->items[i].name, Completion::Kind::Enum, std::to_string(e->items[i].value));
        break;
    case Target::What::Library:
        for (const api::LibraryMemberInfo& m : r.library_members())
            if (t.name == m.library) add(out, m.member, Completion::Kind::Global);
        break;
    case Target::What::Object:
        for (const api::PropInfo* p : r.properties(*t.cls))
            if (!(p->flags & api::NoScript)) add(out, p->name, Completion::Kind::Property, type_text(*p));
        if (t.inst)
            for (auto& c : t.inst->children())
                if (std::string n = c->name(); is_identifier(n))
                    add(out, n, Completion::Kind::Child, std::string(c->class_name()));
        break;
    }
    return out;
}

// Class names for Instance.new("..."), GetService("...") and IsA("...").
std::vector<Completion> class_names(std::string_view before_string) {
    while (!before_string.empty() && before_string.back() == ' ') before_string.remove_suffix(1);
    auto ends = [&](std::string_view s) {
        return before_string.size() >= s.size() && before_string.substr(before_string.size() - s.size()) == s;
    };
    enum { None, Creatable, Services, Any } want = None;
    if (ends("Instance.new(")) want = Creatable;
    else if (ends(":GetService(") || ends(":FindService(")) want = Services;
    else if (ends(":IsA(") || ends("OfClass(") || ends("WhichIsA(")) want = Any;
    std::vector<Completion> out;
    if (want == None) return out;
    const Reflection& r = Reflection::get();
    for (const api::ClassInfo& c : r.classes()) {
        if (r.is_excluded(c.name)) continue;
        if (want == Creatable && (c.flags & (api::Abstract | api::NoCreate | api::Service))) continue;
        if (want == Services && !(c.flags & api::Service)) continue;
        add(out, c.name, Completion::Kind::Class);
    }
    return out;
}

}  // namespace

std::vector<Token> colour_luau(std::string_view source) {
    Luau::Allocator alloc;
    Luau::AstNameTable names(alloc);
    Luau::Lexer lexer(source.data(), source.size(), names);
    lexer.setSkipComments(false);
    std::vector<Token> out;
    for (;;) {
        const Luau::Lexeme& l = lexer.next();
        if (l.type == Luau::Lexeme::Eof) break;
        TokenKind k = kind_of(l);
        if (k != TokenKind::Text) out.push_back(Token{to_pos(l.location.begin), to_pos(l.location.end), k});
    }
    return out;
}

std::vector<Diagnostic> check_luau(std::string_view source) {
    Luau::Allocator alloc;
    Luau::AstNameTable names(alloc);
    Luau::ParseResult parsed = Luau::Parser::parse(source.data(), source.size(), names, alloc);
    std::vector<Diagnostic> out;
    for (const Luau::ParseError& e : parsed.errors)
        out.push_back(Diagnostic{to_pos(e.getLocation().begin), to_pos(e.getLocation().end), e.getMessage(), true});

    GlobalUses globals;
    parsed.root->visit(&globals);
    const Reflection& r = Reflection::get();
    for (Luau::AstExprGlobal* g : globals.uses) {
        std::string_view name = g->name.value;
        if (r.find_global(name) || globals.assigned.count(name)) continue;
        std::string message;
        if (const char* why = r.excluded_global_reason(name))
            message = "'" + std::string(name) + "' is not available in GoBlocks: " + why;
        else
            message = "Unknown global '" + std::string(name) + "'";
        out.push_back(Diagnostic{to_pos(g->location.begin), to_pos(g->location.end), std::move(message), false});
    }
    return out;
}

Completions complete_luau(const std::vector<std::string>& lines, Pos cursor, const Instance* script) {
    Completions result;
    result.from = cursor;
    if (cursor.line < 0 || cursor.line >= int(lines.size())) return result;
    const std::string& line = lines[cursor.line];
    cursor.col = std::clamp(cursor.col, 0, int(line.size()));

    // Inside a comment or string? Ask the lexer, which knows long strings
    // and comments that span lines.
    std::string source;
    for (size_t i = 0; i < lines.size(); ++i) source += (i ? "\n" : "") + lines[i];
    for (const Token& t : colour_luau(source)) {
        if (!(t.begin < cursor)) break;
        // A line comment, or a string with no closing quote yet, still holds
        // the cursor when it sits right at its end.
        bool open_end = t.kind == TokenKind::Comment && t.end.line == t.begin.line;
        if (t.kind == TokenKind::String && t.end.line == t.begin.line && t.end.line == cursor.line) {
            const int len = t.end.col - t.begin.col;
            open_end = len < 2 || line[t.end.col - 1] != line[t.begin.col];
        }
        if (cursor < t.end || (cursor == t.end && open_end)) {
            if (t.kind == TokenKind::Comment) return result;
            if (t.kind == TokenKind::String) {
                if (t.begin.line != cursor.line) return result;
                result.from = Pos{cursor.line, t.begin.col + 1};
                std::string prefix = line.substr(result.from.col, cursor.col - result.from.col);
                for (Completion& c : class_names(std::string_view(line).substr(0, t.begin.col)))
                    if (starts_with_ci(c.text, prefix)) result.items.push_back(std::move(c));
                return result;
            }
        }
    }

    int from = cursor.col;
    while (from > 0 && is_word(line[from - 1])) --from;
    result.from = Pos{cursor.line, from};
    const std::string prefix = line.substr(from, cursor.col - from);
    if (!prefix.empty() && std::isdigit(static_cast<unsigned char>(prefix[0]))) return result;

    std::vector<Completion> all;
    const char before = from > 0 ? line[from - 1] : '\0';
    if (before == '.' || before == ':') {
        if (from >= 2 && line[from - 2] == '.') return result;  // `..` concatenation
        // shortcut: no methods or events yet (`:` lists nothing); they need
        // a member list the class database does not have (design note 0021).
        if (before == ':') return result;
        all = members(resolve_before(line, size_t(from - 1), script));
    } else {
        if (prefix.empty()) return result;  // nothing typed: do not pop up a list of everything
        for (const char* k : kKeywords) add(all, k, Completion::Kind::Keyword);
        for (const api::GlobalInfo& g : Reflection::get().globals())
            add(all, g.name, g.kind == api::GlobalKind::Library ? Completion::Kind::Library : Completion::Kind::Global);
        // Every other name in the script: locals, functions, fields.
        std::set<std::string, std::less<>> seen;
        for (const Completion& c : all) seen.insert(c.text);
        for (size_t l = 0; l < lines.size(); ++l) {
            const std::string& s = lines[l];
            for (size_t i = 0; i < s.size();) {
                if (!is_word(s[i])) {
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j < s.size() && is_word(s[j])) ++j;
                if (std::isdigit(static_cast<unsigned char>(s[i]))) {  // a number such as 10 or 0xFF
                    i = j;
                    continue;
                }
                const bool is_typed_word = int(l) == cursor.line && int(i) == from;
                if (!is_typed_word && j - i > 1 && seen.insert(s.substr(i, j - i)).second)
                    add(all, s.substr(i, j - i), Completion::Kind::Variable);
                i = j;
            }
        }
    }
    for (Completion& c : all)
        if (starts_with_ci(c.text, prefix) && c.text != prefix) result.items.push_back(std::move(c));
    // Names that match the case typed come first, then alphabetical.
    std::stable_sort(result.items.begin(), result.items.end(), [&](const Completion& a, const Completion& b) {
        const bool ea = a.text.compare(0, prefix.size(), prefix) == 0;
        const bool eb = b.text.compare(0, prefix.size(), prefix) == 0;
        if (ea != eb) return ea;
        return a.text < b.text;
    });
    return result;
}

}  // namespace goblocks::codeedit

// JSON writing and reading for packed values. See json.hpp.
#include "json.hpp"

#include <charconv>
#include <cmath>
#include <stdexcept>

namespace goblocks::codec {
namespace {

void write_string(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    static const char* hex = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[c >> 4];
                    out += hex[c & 15];
                } else {
                    // Other bytes go through as they are, invalid UTF-8
                    // included, so a string reads back byte for byte.
                    out += char(c);
                }
        }
    }
    out += '"';
}

void write_number(std::string& out, double d) {
    if (std::isnan(d)) {
        out += "nan";
    } else if (std::isinf(d)) {
        out += d > 0 ? "inf" : "-inf";
    } else {
        // The shortest text that reads back as exactly the same double.
        char buf[32];
        auto r = std::to_chars(buf, buf + sizeof buf, d);
        out.append(buf, r.ptr);
    }
}

void write(std::string& out, const Packed& p, int depth) {
    if (depth > kMaxDepth) throw std::runtime_error("tables are nested too deeply");
    if (std::holds_alternative<Nil>(p.data)) {
        out += "null";
    } else if (auto* b = std::get_if<bool>(&p.data)) {
        out += *b ? "true" : "false";
    } else if (auto* d = std::get_if<double>(&p.data)) {
        write_number(out, *d);
    } else if (auto* s = std::get_if<std::string>(&p.data)) {
        write_string(out, *s);
    } else if (auto* t = std::get_if<PackedTable>(&p.data)) {
        if (!t->array.empty() || t->fields.empty()) {
            out += '[';
            for (size_t i = 0; i < t->array.size(); ++i) {
                if (i) out += ',';
                write(out, t->array[i], depth + 1);
            }
            out += ']';
        } else {
            out += '{';
            for (size_t i = 0; i < t->fields.size(); ++i) {
                if (i) out += ',';
                write_string(out, t->fields[i].first);
                out += ':';
                write(out, t->fields[i].second, depth + 1);
            }
            out += '}';
        }
    } else {
        throw std::runtime_error("a datatype or instance cannot be written as JSON");
    }
}

// A recursive-descent reader over the text, with the position for errors.
struct Reader {
    std::string_view text;
    size_t at = 0;

    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error(std::string("JSON: ") + what + " at byte " + std::to_string(at));
    }
    void skip_space() {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
            ++at;
    }
    bool take(std::string_view word) {
        if (text.substr(at, word.size()) != word) return false;
        at += word.size();
        return true;
    }
    void expect(char c) {
        skip_space();
        if (at >= text.size() || text[at] != c) fail("unexpected character");
        ++at;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    uint32_t hex4() {
        if (at + 4 > text.size()) fail("short \\u escape");
        uint32_t v = 0;
        auto r = std::from_chars(text.data() + at, text.data() + at + 4, v, 16);
        if (r.ptr != text.data() + at + 4) fail("bad \\u escape");
        at += 4;
        return v;
    }
    std::string string() {
        expect('"');
        std::string out;
        while (true) {
            if (at >= text.size()) fail("unterminated string");
            char c = text[at++];
            if (c == '"') return out;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at >= text.size()) fail("unterminated string");
            switch (text[at++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00) {  // high half of a surrogate pair
                        if (!take("\\u")) fail("lone surrogate");
                        uint32_t low = hex4();
                        if (low < 0xDC00 || low >= 0xE000) fail("lone surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp < 0xE000) {
                        fail("lone surrogate");
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: fail("bad escape");
            }
        }
    }
    double number() {
        if (take("nan")) return std::nan("");
        if (take("inf")) return INFINITY;
        if (take("-inf")) return -INFINITY;
        double d = 0;
        auto r = std::from_chars(text.data() + at, text.data() + text.size(), d);
        if (r.ec != std::errc() || r.ptr == text.data() + at) fail("bad number");
        at = size_t(r.ptr - text.data());
        return d;
    }
    Packed value(int depth) {
        if (depth > kMaxDepth) fail("nested too deeply");
        skip_space();
        if (at >= text.size()) fail("unexpected end");
        Packed p;
        char c = text[at];
        if (c == '"') {
            p.data = string();
        } else if (c == '[') {
            ++at;
            PackedTable t;
            skip_space();
            if (!take("]")) {
                do t.array.push_back(value(depth + 1));
                while (skip_space(), take(","));
                expect(']');
            }
            p.data = std::move(t);
        } else if (c == '{') {
            ++at;
            PackedTable t;
            skip_space();
            if (!take("}")) {
                do {
                    skip_space();
                    std::string key = string();
                    expect(':');
                    t.fields.emplace_back(std::move(key), value(depth + 1));
                } while (skip_space(), take(","));
                expect('}');
            }
            p.data = std::move(t);
        } else if (take("null")) {
            p.data = Nil{};
        } else if (take("true")) {
            p.data = true;
        } else if (take("false")) {
            p.data = false;
        } else {
            p.data = number();
        }
        return p;
    }
};

}  // namespace

std::string to_json(const Packed& value) {
    std::string out;
    write(out, value, 0);
    return out;
}

Packed from_json(std::string_view text) {
    Reader r{text};
    Packed p = r.value(0);
    r.skip_space();
    if (r.at != text.size()) r.fail("extra text after the value");
    return p;
}

}  // namespace goblocks::codec

// Plugin settings and their JSON form. See settings.hpp.
#include "settings.hpp"

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace goblocks {

bool SettingValue::operator==(const SettingValue& o) const {
    if (data.index() != o.data.index()) return false;
    if (auto a = std::get_if<std::shared_ptr<SettingArray>>(&data))
        return **a == *std::get<std::shared_ptr<SettingArray>>(o.data);
    if (auto t = std::get_if<std::shared_ptr<SettingTable>>(&data))
        return **t == *std::get<std::shared_ptr<SettingTable>>(o.data);
    return data == o.data;
}

// ---------------------------------------------------------------- writing

static void write_string(std::string& out, std::string_view s) {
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
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);  // UTF-8 passes through as is
                }
        }
    }
    out += '"';
}

// Same limit as the reader, so anything written can be read back. Checked
// before a value is stored, so a too-deep value is refused at SetSetting
// instead of breaking the whole file on the next load.
static constexpr int kMaxDepth = 64;

static void write_value(std::string& out, const SettingValue& v, int depth = 0) {
    if (depth > kMaxDepth) throw std::runtime_error("setting nested more than 64 levels deep");
    std::visit(
        [&](const auto& x) {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                out += "null";
            } else if constexpr (std::is_same_v<T, bool>) {
                out += x ? "true" : "false";
            } else if constexpr (std::is_same_v<T, double>) {
                if (!std::isfinite(x)) {
                    out += "null";
                } else {
                    char buf[32];
                    std::snprintf(buf, sizeof buf, "%.17g", x);  // round-trips exactly
                    out += buf;
                }
            } else if constexpr (std::is_same_v<T, std::string>) {
                write_string(out, x);
            } else if constexpr (std::is_same_v<T, std::shared_ptr<SettingArray>>) {
                out += '[';
                for (std::size_t i = 0; i < x->size(); ++i) {
                    if (i) out += ',';
                    write_value(out, (*x)[i], depth + 1);
                }
                out += ']';
            } else {
                out += '{';
                bool first = true;
                for (const auto& [k, val] : *x) {
                    if (!first) out += ',';
                    first = false;
                    write_string(out, k);
                    out += ':';
                    write_value(out, val, depth + 1);
                }
                out += '}';
            }
        },
        v.data);
}

std::string to_json(const SettingValue& v) {
    std::string out;
    write_value(out, v);
    return out;
}

// ---------------------------------------------------------------- reading

namespace {

class Reader {
public:
    explicit Reader(std::string_view t) : t_(t) {}

    SettingValue document() {
        SettingValue v = value(0);
        skip_space();
        if (i_ != t_.size()) fail("unexpected text after the value");
        return v;
    }

private:
    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error("JSON error at byte " + std::to_string(i_) + ": " + what);
    }
    void skip_space() {
        while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\n' || t_[i_] == '\r' || t_[i_] == '\t')) ++i_;
    }
    bool eat(char c) {
        skip_space();
        if (i_ < t_.size() && t_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    void expect(char c) {
        if (!eat(c)) fail("unexpected character");
    }
    bool word(std::string_view w) {
        if (t_.substr(i_, w.size()) != w) return false;
        i_ += w.size();
        return true;
    }

    SettingValue value(int depth) {
        // Settings are small; a deep nest can only be a damaged file, and
        // refusing it keeps the recursion from overflowing the stack.
        if (depth > kMaxDepth) fail("nested too deeply");
        skip_space();
        if (i_ >= t_.size()) fail("unexpected end");
        char c = t_[i_];
        if (c == '{') return table(depth);
        if (c == '[') return array(depth);
        if (c == '"') return SettingValue(string());
        if (word("true")) return SettingValue(true);
        if (word("false")) return SettingValue(false);
        if (word("null")) return SettingValue();
        return SettingValue(number());
    }

    SettingValue table(int depth) {
        expect('{');
        SettingTable t;
        if (eat('}')) return SettingValue(std::move(t));
        do {
            skip_space();
            if (i_ >= t_.size() || t_[i_] != '"') fail("expected a key");
            std::string k = string();
            expect(':');
            t[std::move(k)] = value(depth + 1);
        } while (eat(','));
        expect('}');
        return SettingValue(std::move(t));
    }

    SettingValue array(int depth) {
        expect('[');
        SettingArray a;
        if (eat(']')) return SettingValue(std::move(a));
        do a.push_back(value(depth + 1));
        while (eat(','));
        expect(']');
        return SettingValue(std::move(a));
    }

    static void append_utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    unsigned hex4() {
        if (i_ + 4 > t_.size()) fail("short \\u escape");
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            char h = t_[i_++];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= unsigned(h - '0');
            else if (h >= 'a' && h <= 'f') v |= unsigned(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') v |= unsigned(h - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }

    std::string string() {
        ++i_;  // opening quote
        std::string out;
        while (true) {
            if (i_ >= t_.size()) fail("unterminated string");
            char c = t_[i_++];
            if (c == '"') return out;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i_ >= t_.size()) fail("unterminated string");
            char e = t_[i_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = hex4();
                    // A surrogate pair spells one character above U+FFFF.
                    if (cp >= 0xD800 && cp < 0xDC00 && t_.substr(i_, 2) == "\\u") {
                        i_ += 2;
                        unsigned lo = hex4();
                        if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else fail("bad surrogate pair");
                    }
                    // A lone surrogate is not a character; writing it out
                    // would make invalid UTF-8. Use the replacement mark.
                    if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;
                    append_utf8(out, cp);
                    break;
                }
                default: fail("bad escape");
            }
        }
    }

    double number() {
        std::size_t start = i_;
        if (i_ < t_.size() && t_[i_] == '-') ++i_;
        while (i_ < t_.size() && std::string_view("0123456789.eE+-").find(t_[i_]) != std::string_view::npos) ++i_;
        if (start == i_) fail("unexpected character");
        std::string s(t_.substr(start, i_ - start));
        // strtod is locale-dependent; the "C" locale is what GoBlocks runs
        // in, and this text is always ASCII digits.
        char* end = nullptr;
        double d = std::strtod(s.c_str(), &end);
        if (end != s.c_str() + s.size()) fail("bad number");
        return d;
    }

    std::string_view t_;
    std::size_t i_ = 0;
};

}  // namespace

SettingValue from_json(std::string_view text) { return Reader(text).document(); }

// ---------------------------------------------------------------- PluginSettings

PluginSettings::PluginSettings(std::filesystem::path file) : file_(std::move(file)) {
    if (file_.empty()) return;
    std::error_code ec;
    if (!std::filesystem::exists(file_, ec)) return;
    std::ifstream in(file_, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    if (!in && !in.eof()) {
        load_error_ = "could not read " + file_.string();
        return;
    }
    try {
        SettingValue v = from_json(ss.str());
        if (auto t = std::get_if<std::shared_ptr<SettingTable>>(&v.data)) values_ = **t;
        else load_error_ = file_.string() + " does not hold a table";
    } catch (const std::exception& e) {
        load_error_ = file_.string() + ": " + e.what();
    }
}

SettingValue PluginSettings::get(std::string_view key) const {
    auto it = values_.find(key);
    return it == values_.end() ? SettingValue() : it->second;
}

void PluginSettings::set(std::string_view key, SettingValue value) {
    // The value sits one level inside the file's table.
    if (!value.is_nil()) to_json(SettingValue(SettingTable{{std::string(key), value}}));  // throws if too deep
    if (value.is_nil()) {
        auto it = values_.find(key);
        if (it == values_.end()) return;
        values_.erase(it);
    } else {
        values_[std::string(key)] = std::move(value);
    }
    save();
}

void write_json_file(const std::filesystem::path& file, const SettingValue& value) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    // Write a temporary file and rename it over the old one, so a crash
    // mid-write leaves the previous contents rather than half a file.
    auto tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << to_json(value) << '\n';
        if (!out) throw std::runtime_error("could not write " + tmp.string());
    }
    std::filesystem::rename(tmp, file, ec);
    if (ec) throw std::runtime_error("could not replace " + file.string() + ": " + ec.message());
}

void PluginSettings::save() const {
    if (!file_.empty()) write_json_file(file_, SettingValue(values_));
}

}  // namespace goblocks

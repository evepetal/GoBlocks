#include "xml.hpp"

#include <cstdint>
#include <cstring>

#include "document.hpp"
#include "format_error.hpp"

namespace goblocks::formats {

const std::string* XmlNode::attribute(std::string_view key) const {
    for (const auto& [k, v] : attributes)
        if (k == key) return &v;
    return nullptr;
}

void XmlNode::set_attribute(std::string key, std::string value) {
    for (auto& [k, v] : attributes)
        if (k == key) { v = std::move(value); return; }
    attributes.emplace_back(std::move(key), std::move(value));
}

const XmlNode* XmlNode::child(std::string_view child_name) const {
    for (const auto& c : children)
        if (c.name == child_name) return &c;
    return nullptr;
}

const XmlNode* XmlNode::child_nocase(std::string_view child_name) const {
    auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
    for (const auto& c : children) {
        if (c.name.size() != child_name.size()) continue;
        bool same = true;
        for (size_t i = 0; i < c.name.size() && same; ++i) same = lower(c.name[i]) == lower(child_name[i]);
        if (same) return &c;
    }
    return nullptr;
}

XmlNode& XmlNode::add_child(std::string child_name) {
    children.emplace_back();
    children.back().name = std::move(child_name);
    return children.back();
}

// ---------------------------------------------------------------- reading

namespace {

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text) {}

    XmlNode document() {
        skip_bom();
        bool have_root = false;
        XmlNode root;
        while (true) {
            skip_space();
            if (at_end()) break;
            if (starts("<?")) { skip_past("?>"); continue; }
            if (starts("<!--")) { skip_past("-->"); continue; }
            if (starts("<!DOCTYPE")) { skip_doctype(); continue; }
            if (peek() == '<') {
                if (have_root) fail("more than one root element");
                root = element();
                have_root = true;
                continue;
            }
            fail("text outside the root element");
        }
        if (!have_root) fail("no root element");
        return root;
    }

private:
    [[noreturn]] void fail(const std::string& why) const {
        throw FormatError{"XML error on line " + std::to_string(line_) + ": " + why};
    }
    bool at_end() const { return pos_ >= s_.size(); }
    char peek() const { return at_end() ? '\0' : s_[pos_]; }
    bool starts(std::string_view p) const { return s_.substr(pos_, p.size()) == p; }
    void advance(size_t n = 1) {
        for (size_t i = 0; i < n && pos_ < s_.size(); ++i)
            if (s_[pos_++] == '\n') ++line_;
    }
    static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    void skip_space() { while (!at_end() && is_space(peek())) advance(); }
    void skip_bom() { if (starts("\xEF\xBB\xBF")) pos_ += 3; }
    void skip_past(std::string_view end) {
        size_t at = s_.find(end, pos_);
        if (at == std::string_view::npos) fail("unterminated '" + std::string(end) + "'");
        advance(at + end.size() - pos_);
    }
    void skip_doctype() {
        // Skip to the matching '>' (an internal subset sits in brackets).
        int depth = 0;
        while (!at_end()) {
            char c = peek();
            advance();
            if (c == '[') ++depth;
            else if (c == ']') --depth;
            else if (c == '>' && depth <= 0) return;
        }
        fail("unterminated DOCTYPE");
    }
    void expect(char c) {
        if (peek() != c) fail(std::string("expected '") + c + "'");
        advance();
    }

    static bool name_char(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '-' || c == '.' || c == ':' || static_cast<unsigned char>(c) >= 0x80;
    }
    std::string name() {
        size_t start = pos_;
        while (!at_end() && name_char(peek())) advance();
        if (pos_ == start) fail("expected a name");
        return std::string(s_.substr(start, pos_ - start));
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) {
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

    // Reads an entity reference starting at '&'.
    void entity(std::string& out) {
        size_t semi = s_.find(';', pos_);
        if (semi == std::string_view::npos || semi - pos_ > 12) fail("bad entity reference");
        std::string_view ref = s_.substr(pos_ + 1, semi - pos_ - 1);
        if (ref == "lt") out += '<';
        else if (ref == "gt") out += '>';
        else if (ref == "amp") out += '&';
        else if (ref == "quot") out += '"';
        else if (ref == "apos") out += '\'';
        else if (ref.size() > 1 && ref[0] == '#') {
            uint32_t cp = 0;
            bool hex = ref[1] == 'x' || ref[1] == 'X';
            std::string_view digits = ref.substr(hex ? 2 : 1);
            if (digits.empty()) fail("bad character reference");
            for (char c : digits) {
                uint32_t d;
                if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
                else if (hex && c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
                else if (hex && c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
                else fail("bad character reference");
                cp = cp * (hex ? 16 : 10) + d;
                if (cp > 0x10FFFF) fail("character reference out of range");
            }
            append_utf8(out, cp);
        } else {
            fail("unknown entity &" + std::string(ref) + ";");
        }
        advance(semi + 1 - pos_);
    }

    // Character data up to the next '<', with line endings normalised to
    // '\n' as XML requires (a carriage return written as &#13; survives).
    void char_data(std::string& out) {
        while (!at_end() && peek() != '<') {
            char c = peek();
            if (c == '&') { entity(out); continue; }
            if (c == '\r') {
                advance();
                if (peek() == '\n') advance();
                out += '\n';
                continue;
            }
            out += c;
            advance();
        }
    }

    std::string attribute_value() {
        char q = peek();
        if (q != '"' && q != '\'') fail("attribute value must be quoted");
        advance();
        std::string v;
        while (!at_end() && peek() != q) {
            char c = peek();
            if (c == '<') fail("'<' in attribute value");
            if (c == '&') { entity(v); continue; }
            // Attribute values normalise whitespace characters to spaces.
            if (c == '\r' || c == '\n' || c == '\t') {
                if (c == '\r' && pos_ + 1 < s_.size() && s_[pos_ + 1] == '\n') advance();
                v += ' ';
                advance();
                continue;
            }
            v += c;
            advance();
        }
        if (at_end()) fail("unterminated attribute value");
        advance();
        return v;
    }

    // Reads a start tag at '<'. Returns true if it was self-closing.
    bool start_tag(XmlNode& node) {
        node.line = line_;
        expect('<');
        node.name = name();
        while (true) {
            skip_space();
            if (starts("/>")) { advance(2); return true; }
            if (peek() == '>') { advance(); return false; }
            std::string key = name();
            skip_space();
            expect('=');
            skip_space();
            if (node.attribute(key)) fail("attribute '" + key + "' given twice");
            node.attributes.emplace_back(std::move(key), attribute_value());
        }
    }

    static void finish(XmlNode& node, std::string& text) {
        if (node.children.empty()) {
            node.text = std::move(text);
        } else {
            // Mixed content does not occur in place files; keep any
            // non-whitespace text rather than lose it silently.
            bool blank = true;
            for (char c : text) blank &= is_space(c);
            if (!blank) node.text = std::move(text);
        }
    }

    // Reads one element and everything inside it. Uses an explicit stack
    // rather than recursion, so nesting depth costs heap, not call stack.
    XmlNode element() {
        struct Open {
            XmlNode node;
            std::string text;
        };
        std::vector<Open> stack;
        XmlNode first;
        if (start_tag(first)) return first;
        stack.push_back({std::move(first), {}});
        while (true) {
            Open& top = stack.back();
            if (at_end()) fail("element <" + top.node.name + "> is not closed");
            if (starts("</")) {
                advance(2);
                std::string end = name();
                if (end != top.node.name) fail("</" + end + "> does not close <" + top.node.name + ">");
                skip_space();
                expect('>');
                finish(top.node, top.text);
                XmlNode done = std::move(top.node);
                stack.pop_back();
                if (stack.empty()) return done;
                stack.back().node.children.push_back(std::move(done));
                continue;
            }
            if (starts("<!--")) { skip_past("-->"); continue; }
            if (starts("<![CDATA[")) {
                advance(9);
                size_t at = s_.find("]]>", pos_);
                if (at == std::string_view::npos) fail("unterminated CDATA");
                top.text.append(s_.substr(pos_, at - pos_));
                advance(at + 3 - pos_);
                continue;
            }
            if (starts("<?")) { skip_past("?>"); continue; }
            if (peek() == '<') {
                XmlNode child;
                if (start_tag(child)) {
                    top.node.children.push_back(std::move(child));
                } else {
                    // Instances nest one element per level, plus a few
                    // levels of wrapping (root, Properties, a value's fields).
                    if (stack.size() >= static_cast<size_t>(kMaxTreeDepth) + 16) fail("elements nested too deeply");
                    stack.push_back({std::move(child), {}});
                }
                continue;
            }
            char_data(top.text);
        }
    }

    std::string_view s_;
    size_t pos_ = 0;
    int line_ = 1;
};

}  // namespace

XmlNode parse_xml(std::string_view text) { return Parser(text).document(); }

// ---------------------------------------------------------------- writing

namespace {

void escape(std::string& out, std::string_view s, bool in_attribute) {
    for (char c : s) {
        switch (c) {
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '&': out += "&amp;"; break;
            // Written as references so a reader's line-ending and attribute
            // normalisation cannot change them.
            case '\r': out += "&#13;"; break;
            case '"': out += in_attribute ? "&quot;" : "\""; break;
            case '\n': out += in_attribute ? "&#10;" : "\n"; break;
            case '\t': out += in_attribute ? "&#9;" : "\t"; break;
            default: out += c;
        }
    }
}

}  // namespace

namespace {

void open_tag(std::string& out, const XmlNode& node, size_t depth) {
    out.append(depth * 2, ' ');
    out += '<';
    out += node.name;
    for (const auto& [k, v] : node.attributes) {
        out += ' ';
        out += k;
        out += "=\"";
        escape(out, v, true);
        out += '"';
    }
}

void close_tag(std::string& out, const XmlNode& node) {
    out += "</";
    out += node.name;
    out += ">\n";
}

}  // namespace

// Iterative for the same reason as the reader: depth must not cost stack.
void write_xml_element(std::string& out, const XmlNode& root, int base_depth) {
    struct Frame {
        const XmlNode* node;
        size_t next_child;
    };
    std::vector<Frame> stack{{&root, 0}};
    auto depth = [&] { return static_cast<size_t>(base_depth) + stack.size() - 1; };
    // Writes a node's start; returns true if it still needs its children and end tag.
    auto begin = [&](const XmlNode& node) {
        open_tag(out, node, depth());
        if (node.children.empty()) {
            if (node.text.empty()) {
                out += "/>\n";
            } else {
                out += '>';
                escape(out, node.text, false);
                close_tag(out, node);
            }
            return false;
        }
        out += ">\n";
        return true;
    };
    if (!begin(root)) return;
    while (!stack.empty()) {
        Frame& f = stack.back();
        if (f.next_child < f.node->children.size()) {
            const XmlNode& child = f.node->children[f.next_child++];
            stack.push_back({&child, 0});
            if (!begin(child)) stack.pop_back();
            continue;
        }
        out.append(depth() * 2, ' ');
        close_tag(out, *f.node);
        stack.pop_back();
    }
}

std::string write_xml(const XmlNode& root) {
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    write_xml_element(out, root, 0);
    return out;
}

bool xml_safe(std::string_view text) {
    size_t i = 0;
    while (i < text.size()) {
        auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') return false;
            if (c == 0x7F) return false;
            ++i;
            continue;
        }
        size_t len = (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > text.size()) return false;
        uint32_t cp = c & (len == 2 ? 0x1F : len == 3 ? 0x0F : 0x07);
        for (size_t k = 1; k < len; ++k) {
            auto cc = static_cast<unsigned char>(text[i + k]);
            if ((cc >> 6) != 0x2) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        // Reject overlong forms, surrogates, out-of-range values and the
        // two non-characters XML forbids.
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return false;
        if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF || cp == 0xFFFE || cp == 0xFFFF) return false;
        i += len;
    }
    return true;
}

}  // namespace goblocks::formats

// A small XML reader and writer: just enough of XML for place files.
//
// Written here rather than pulled in as a library because the formats need
// only elements, attributes and text, and because the writer must control
// layout exactly (one property per line) to keep native files diffable.
// Supports comments, CDATA, processing instructions and character and the
// five standard entity references. DOCTYPE declarations are skipped; no
// external entities are ever loaded.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace goblocks::formats {

struct XmlNode {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<XmlNode> children;  // element children only
    // Character data directly inside this element, CDATA included. For an
    // element that has element children, whitespace between them is dropped.
    std::string text;
    int line = 0;  // where the element starts, for error messages

    const std::string* attribute(std::string_view key) const;
    void set_attribute(std::string key, std::string value);
    const XmlNode* child(std::string_view child_name) const;
    // Same, ignoring ASCII case: some Roblox writers vary the case of
    // value fields (Density / density).
    const XmlNode* child_nocase(std::string_view child_name) const;
    XmlNode& add_child(std::string child_name);
};

// Parses a whole document and returns its root element. Throws FormatError
// with a line number on malformed input.
XmlNode parse_xml(std::string_view text);

// Writes a document with an XML declaration and two-space indentation. An
// element with text and no children is written on one line, with its text
// exactly as stored (so multi-line text such as script source survives).
std::string write_xml(const XmlNode& root);

// Writes one element (no declaration), indented by `depth` levels.
void write_xml_element(std::string& out, const XmlNode& node, int depth);

// True when every character can be stored in XML 1.0 text: valid UTF-8 and
// no control characters other than tab, line feed and carriage return.
bool xml_safe(std::string_view text);

}  // namespace goblocks::formats

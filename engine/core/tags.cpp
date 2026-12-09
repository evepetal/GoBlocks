// Instance tags (AddTag, RemoveTag, HasTag, GetTags) and the tree signals
// that report them. The tags live in the hidden Tags property, one per
// line, so files, Clone and undo carry them like any other property.
#include "instance.hpp"

#include <algorithm>

namespace goblocks {
namespace {

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        out.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

std::string join(const std::vector<std::string>& tags) {
    std::string out;
    for (const auto& t : tags) {
        if (!out.empty()) out += '\n';
        out += t;
    }
    return out;
}

}  // namespace

std::vector<std::string> Instance::tags() const {
    Value v = get("Tags", Access::Engine);
    auto* text = std::get_if<std::string>(&v);
    return text ? split(*text) : std::vector<std::string>{};
}

bool Instance::has_tag(std::string_view tag) const {
    for (const auto& t : tags())
        if (t == tag) return true;
    return false;
}

void Instance::add_tag(std::string_view tag) {
    // The newline separates tags in the stored text. Whether the reference
    // engine limits tag names otherwise is unverified; we add no limit.
    if (tag.find('\n') != std::string_view::npos) throw PropertyError{"A tag cannot contain a line break"};
    if (has_tag(tag)) return;
    std::vector<std::string> list = tags();
    list.emplace_back(tag);
    set("Tags", join(list), Access::Engine);
}

void Instance::remove_tag(std::string_view tag) {
    std::vector<std::string> list = tags();
    auto it = std::find(list.begin(), list.end(), tag);
    if (it == list.end()) return;
    list.erase(it);
    set("Tags", join(list), Access::Engine);
}

void Instance::announce_tag_changes(const std::string& old_text) {
    std::vector<std::string> before = split(old_text), after = tags();
    auto has = [](const std::vector<std::string>& v, const std::string& t) {
        return std::find(v.begin(), v.end(), t) != v.end();
    };
    // Ancestors are collected first so a handler that moves this instance
    // doesn't change who hears the rest.
    std::vector<std::shared_ptr<Instance>> hearers;
    for (Instance* a = this; a; a = a->parent_) hearers.push_back(a->shared_from_this());
    for (const auto& t : before)
        if (!has(after, t))
            for (const auto& h : hearers) h->tag_changed_below_.fire(this, t, false);
    for (const auto& t : after)
        if (!has(before, t))
            for (const auto& h : hearers) h->tag_changed_below_.fire(this, t, true);
}

}  // namespace goblocks

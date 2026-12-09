// Properties panel: every property of the selected instance, grouped by the
// categories in api/classes.gbapi, with one editor widget per value type.
#include "editor.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <map>

#include "style.hpp"

namespace goblocks::editor {

namespace {
const char* enum_item_name(const api::EnumInfo* e, int32_t value) {
    for (uint16_t i = 0; e && i < e->count; ++i)
        if (e->items[i].value == value) return e->items[i].name;
    return "?";
}
}  // namespace

void Editor::draw_properties() {
    std::string title = selection_.size() == 1
                            ? std::string(kProperties) + " - " + std::string(selection_[0]->class_name()) + " \"" +
                                  selection_[0]->name() + "\"###" + kProperties
                            : std::string(kProperties) + "###" + kProperties;
    if (!ImGui::Begin(title.c_str(), &show_properties_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Filter Properties", properties_search_, sizeof properties_search_);
    if (selection_.size() != 1) {
        ImGui::TextColored(kTextDim, selection_.empty() ? "Select an object to see its properties."
                                                        : "Editing several objects at once arrives in M2.");
        ImGui::End();
        return;
    }
    Instance* inst = selection_[0];
    const Reflection& r = Reflection::get();

    // Group properties by category in the order the database lists them.
    std::vector<std::string> order;
    std::map<std::string, std::vector<const api::PropInfo*>> groups;
    for (const api::PropInfo* p : r.properties(inst->class_info())) {
        if ((p->flags & api::Hidden) || !contains_ci(p->name, properties_search_)) continue;
        if (!groups.count(p->category)) order.push_back(p->category);
        groups[p->category].push_back(p);
    }
    ImGui::PushStyleColor(ImGuiCol_Header, rgb(42, 46, 54));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, rgb(52, 57, 66));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, rgb(60, 66, 76));
    for (const std::string& cat : order) {
        if (!ImGui::CollapsingHeader(cat.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
        if (!ImGui::BeginTable(cat.c_str(), 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) continue;
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        for (const api::PropInfo* p : groups[cat]) {
            const bool ro = (p->flags & api::ReadOnly) || std::string_view(p->name) == "Parent" ||
                            std::string_view(p->name) == "ClassName";
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(ro ? kTextDim : kText, "%s", p->name);
            ImGui::TableSetColumnIndex(1);
            ImGui::PushID(p->name);
            ImGui::SetNextItemWidth(-1);
            ImGui::BeginDisabled(ro);
            Value v = inst->get(p->name, Access::Engine);
            bool changed = false;
            std::visit(
                [&](auto& x) {
                    using X = std::decay_t<decltype(x)>;
                    if constexpr (std::is_same_v<X, bool>) changed = ImGui::Checkbox("##v", &x);
                    else if constexpr (std::is_same_v<X, int64_t>) changed = ImGui::DragScalar("##v", ImGuiDataType_S64, &x, 1.0f);
                    else if constexpr (std::is_same_v<X, double>) changed = ImGui::DragScalar("##v", ImGuiDataType_Double, &x, 0.05f, nullptr, nullptr, "%.3f");
                    else if constexpr (std::is_same_v<X, std::string>) changed = ImGui::InputText("##v", &x, ImGuiInputTextFlags_EnterReturnsTrue);
                    else if constexpr (std::is_same_v<X, Color3>) changed = ImGui::ColorEdit3("##v", &x.r, ImGuiColorEditFlags_Uint8);
                    else if constexpr (std::is_same_v<X, Vector3>) changed = ImGui::DragFloat3("##v", &x.x, 0.1f);
                    else if constexpr (std::is_same_v<X, Vector2>) changed = ImGui::DragFloat2("##v", &x.x, 0.1f);
                    else if constexpr (std::is_same_v<X, CFrame>) changed = ImGui::DragFloat3("##v", &x.pos.x, 0.1f);
                    else if constexpr (std::is_same_v<X, UDim>) {
                        float s[2] = {x.scale, float(x.offset)};
                        if ((changed = ImGui::DragFloat2("##v", s, 0.01f))) x = UDim{s[0], int32_t(s[1])};
                    } else if constexpr (std::is_same_v<X, UDim2>) {
                        float s[4] = {x.x.scale, float(x.x.offset), x.y.scale, float(x.y.offset)};
                        if ((changed = ImGui::DragFloat4("##v", s, 0.01f)))
                            x = UDim2{{s[0], int32_t(s[1])}, {s[2], int32_t(s[3])}};
                    } else if constexpr (std::is_same_v<X, Rect>) changed = ImGui::DragFloat4("##v", &x.min.x, 0.5f);
                    else if constexpr (std::is_same_v<X, BrickColor>) changed = ImGui::DragInt("##v", &x.number, 1.0f, 1, 1032);
                    else if constexpr (std::is_same_v<X, EnumValue>) {
                        const api::EnumInfo* e = r.find_enum(p->type_arg);
                        if (ImGui::BeginCombo("##v", enum_item_name(e, x.value))) {
                            for (uint16_t i = 0; e && i < e->count; ++i)
                                if (ImGui::Selectable(e->items[i].name, e->items[i].value == x.value)) {
                                    x.value = e->items[i].value;
                                    changed = true;
                                }
                            ImGui::EndCombo();
                        }
                    } else if constexpr (std::is_same_v<X, InstanceRef>) {
                        Instance* target = x.get();
                        ImGui::TextUnformatted(target ? target->name().c_str() : "nil");
                    } else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) {
                        ImGui::TextUnformatted(x ? "Custom" : "Default");
                    } else {
                        ImGui::TextColored(kTextDim, "-");
                    }
                },
                v);
            ImGui::EndDisabled();
            if (changed && !ro) {
                try {
                    inst->set(p->name, v, Access::Engine);
                    pending_step_ = std::string("Change ") + p->name;  // closed when the widget is let go
                } catch (const PropertyError& e) {
                    log(LogLine::Error, e.message);
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleColor(3);
    ImGui::End();
}

}  // namespace goblocks::editor

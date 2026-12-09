#include "NodePicker.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <Widgets/FieldDrawers/PickerParts.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kNodeDrawerName = "node";
        /// A longer name is cut in the row's ImGui label only
        constexpr size_t kRowLabelSize = 256;

        /// What a lookup of a name finds
        struct NodeMatch {
            const SceneNode* first = nullptr;  ///< the first depth first
            uint32_t count = 0;
        };

        /// The text of the search box: one for every node picker, since one list is open at a time
        char (&NodeSearch()) [kPickerSearchSize] {
            static char search[kPickerSearchSize] = {};
            return search;
        }

        void FindByName(const SceneNode& parent, StringView name, NodeMatch& match) {
            for (const IntrusivePtr<SceneNode>& child : parent.GetChildren()) {
                if (child->GetName().ToStringView() == name) {
                    if (match.count == 0) {
                        match.first = child.Get();
                    }
                    ++match.count;
                }
                FindByName(*child, name, match);
            }
        }

        /// Says that a lookup of @p name finds no node, or one of several
        void DrawNameWarning(StringView name, const NodeMatch& match) {
            if (name.empty() || match.count == 1) {
                return;
            }
            const ImVec4& color = GetImGuiPalette().warning;
            if (match.count == 0) {
                ImGui::TextColored(color, "No node of the scene has this name");
            } else {
                ImGui::TextColored(color, "%u nodes have this name: the first one is found", match.count);
            }
        }

        /// The rows of the named nodes below @p parent whose name holds @p search; a click answers through @p chosen
        void DrawRows(const SceneNode& parent, int depth, StringView search, const SceneNode* current, Optional<PoolString>& chosen) {
            for (const IntrusivePtr<SceneNode>& child : parent.GetChildren()) {
                const StringView name = child->GetName().ToStringView();
                if (!name.empty() && ContainsIgnoreAsciiCase(name, search)) {
                    // A search shows the matches alone, which an indent would hang under rows that are not there
                    const float indent = search.empty() ? static_cast<float>(depth) * ImGui::GetStyle().IndentSpacing : 0.0f;
                    char label[kRowLabelSize];
                    snprintf(label, sizeof(label), "%.*s##picker_node", static_cast<int>(name.size()), name.data());
                    // ImGui reads an indent of zero as its default one
                    if (indent > 0.0f) {
                        ImGui::Indent(indent);
                    }
                    ImGui::PushID(static_cast<int>(child->GetRuntimeId()));
                    if (ImGui::Selectable(label, child.Get() == current)) {
                        chosen = child->GetName();
                    }
                    ImGui::PopID();
                    if (indent > 0.0f) {
                        ImGui::Unindent(indent);
                    }
                }
                DrawRows(*child, name.empty() ? depth : depth + 1, search, current, chosen);
            }
        }

        Optional<PoolString> DrawNodeList(const SceneNode& root, StringView current) {
            char (&search)[kPickerSearchSize] = NodeSearch();
            DrawPickerSearch(search, 0.0f);
            NodeMatch match;
            if (!current.empty()) {
                FindByName(root, current, match);
            }
            DrawNameWarning(current, match);

            Optional<PoolString> chosen;
            if (BeginPickerList()) {
                char none[kRowLabelSize];
                snprintf(none, sizeof(none), "%.*s%s", static_cast<int>(kPickerNoneText.size()), kPickerNoneText.data(), kPickerNoneId);
                if (ImGui::Selectable(none, current.empty())) {
                    chosen = PoolString{};
                }
                DrawRows(root, 0, StringView(search), match.first, chosen);
            }
            ImGui::EndChild();
            return chosen;
        }

        const SceneNode* ActiveSceneRoot() {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
            return scene != nullptr ? &scene->GetRootNode() : nullptr;
        }

        /// The picker over the active scene and the name as free text: a node may be made at run time only. With no active scene, the text alone
        Optional<PoolString> DrawNodeName(const FieldDrawerContext& context, const void* value, StringView current) {
            const SceneNode* const root = ActiveSceneRoot();
            const bool withPicker = root != nullptr && !context.attributes.readOnly;
            return DrawPickedNameField(context, value, current, withPicker, [root, current](const char* id) { return DrawNodePicker(id, *root, current); });
        }

        bool EditPoolStringNode(const FieldDrawerContext& context, PoolString& value) {
            const Optional<PoolString> name = DrawNodeName(context, &value, value.ToStringView());
            if (!name) {
                return false;
            }
            value = *name;
            return true;
        }

        bool EditStringNode(const FieldDrawerContext& context, String& value) {
            const Optional<PoolString> name = DrawNodeName(context, &value, StringView(value));
            if (!name) {
                return false;
            }
            const StringView text = name->ToStringView();
            value.assign(text.data(), text.size());
            return true;
        }

    }  // namespace

    Optional<PoolString> DrawNodePicker(const char* id, const SceneNode& root, StringView current) {
        return DrawPickerButton(
            id, ICON_LC_LIST_TREE, current,
            [&root, current] {
                if (current.empty()) {
                    ImGui::TextUnformatted("Pick a node");
                    return;
                }
                ImGui::TextUnformatted(current.data(), current.data() + current.size());
                NodeMatch match;
                FindByName(root, current, match);
                DrawNameWarning(current, match);
            },
            [] { NodeSearch()[0] = '\0'; }, [&root, current](ImGuiID) { return DrawNodeList(root, current); });
    }

    void AddNodeFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForName<PoolString>(kNodeDrawerName, EditPoolStringNode);
        drawers.SetForName<String>(kNodeDrawerName, EditStringNode);
    }

}  // namespace BECore

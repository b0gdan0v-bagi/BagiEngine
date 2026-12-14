#include "EditorSelectionControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Generated/EditorSelectionControl.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kMethod = "editor_selection";

        void HandleSelection(ControlCall& call) {
            SceneSelectionRead selection;
            if (ISceneEditorHost* const host = SceneEditorHostRegistry::GetInstance().Get()) {
                selection = host->ReadSelection();
            }
            EditorSelectionAnswer answer;
            answer.count = selection.count;
            answer.scene = TextView(StringView(selection.scene));
            answer.truncated = selection.count > selection.nodes.size();
            answer.nodes.reserve(selection.nodes.size());
            for (const SceneSelectedNode& node : selection.nodes) {
                EditorSelectionNodeAnswer entry;
                entry.id = node.id;
                entry.name = TextView(StringView(node.name));
                if (!node.path.empty()) {
                    entry.path = TextView(StringView(node.path));
                }
                entry.components.reserve(node.components.size());
                for (const String& component : node.components) {
                    entry.components.push_back(TextView(StringView(component)));
                }
                answer.nodes.push_back(std::move(entry));
            }
            if (!selection.nodes.empty() && !selection.nodes.back().path.empty()) {
                answer.primary = TextView(StringView(selection.nodes.back().path));
            }
            if (selection.hasUIElement) {
                EditorSelectionUIElementAnswer element;
                element.name = TextView(StringView(selection.uiName));
                element.node = TextView(StringView(selection.uiNode));
                answer.uiElement = element;
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    SceneSelectedNode DescribeSelectedNode(const SceneNode& node) {
        SceneSelectedNode described;
        described.id = node.GetRuntimeId();
        described.name = String(node.GetName().ToStringView());
        described.components.reserve(node.GetComponents().size());
        for (const auto& component : node.GetComponents()) {
            described.components.push_back(String(component->GetTypeMeta().typeName));
        }
        size_t depth = 0;
        for (const SceneNode* at = &node; at->GetParent() != nullptr; at = at->GetParent()) {
            ++depth;
        }
        if (depth > 0 && depth <= SceneNodePathLimits::kMaxSegments) {
            AppendSceneNodePath(described.path, node);
            if (described.path.size() > SceneNodePathLimits::kMaxPathBytes) {
                described.path.clear();
            }
        }
        return described;
    }

    void RegisterEditorSelectionControl(ControlService& service) {
        service.RegisterHandler(kMethod, [](ControlCall& call) { HandleSelection(call); });
        service.DescribeMethod(kMethod, {"The nodes the person has selected in the Scene Editor, the primary last, with their paths, ids and component types, and the canvas element selected in "
                                         "\"UI elements\"; nothing selected is an empty list",
                                         {},
                                         /*quiet=*/true});
    }

    void UnregisterEditorSelectionControl(ControlService& service) {
        service.UnregisterHandler(kMethod);
    }

}  // namespace BECore

#include "TutorialTarget.h"

#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/UI/UICanvasComponent.h>

namespace BECore {

    namespace {

        constexpr char kElementSeparator = '/';

        /// The node at @p path when it can be seen: it is there, visible, and neither it nor an ancestor is hidden
        const SceneNode* FindShownNode(Scene& scene, StringView path, String& scratch) {
            const auto found = FindSceneNodeByPath(scene.GetRootNode(), path, scratch);
            if (!found.has_value() || *found == nullptr || !(*found)->IsVisibleInTree()) {
                return nullptr;
            }
            for (const SceneNode* node = *found; node != nullptr; node = node->GetParent()) {
                if (node->HasEditorFlag(EditorFlags::Hidden)) {
                    return nullptr;
                }
            }
            return *found;
        }

        /// The first element called @p name below @p parent, depth first. By text, so a name of a document is never interned
        const UIElement* FindElementBelow(const UIElement& parent, StringView name) {
            for (const auto& child : parent.children) {
                if (child->name.ToStringView() == name) {
                    return child.Get();
                }
                if (const UIElement* found = FindElementBelow(*child, name)) {
                    return found;
                }
            }
            return nullptr;
        }

        const UIElement* FindElementByPath(const UIElement& root, StringView path) {
            const UIElement* element = &root;
            size_t begin = 0;
            while (element != nullptr) {
                const size_t end = path.find(kElementSeparator, begin);
                const StringView name = path.substr(begin, end - begin);
                // An empty name would find an element that has none
                element = name.empty() ? nullptr : FindElementBelow(*element, name);
                if (end == StringView::npos) {
                    break;
                }
                begin = end + 1;
            }
            return element;
        }

        Optional<Rect> FindElementRect(const SceneNode& node, StringView path) {
            const auto canvas = node.GetComponent<UICanvasComponent>();
            if (!canvas || !canvas->IsEnabled() || !canvas->IsShown() || !canvas->GetLayout().HasLayout()) {
                return {};
            }
            const UIElement* element = FindElementByPath(canvas->GetRoot(), path);
            if (element == nullptr) {
                return {};
            }
            const Rect& rect = element->rect;
            return canvas->GetLayout().GetResolved().transform.ToOutput(rect.x, rect.y, rect.w, rect.h);
        }

        /// The unturned rect around the node's box as the scene has it
        Optional<Rect> FindNodeRect(const Scene& scene, const SceneNode& node) {
            const Optional<NodeBox> box = FindNodeBox(node);
            if (!box || box->IsFlat() || !(box->GetSize().x > 0.0f) || !(box->GetSize().y > 0.0f)) {
                return {};
            }
            const Rect bounds = box->GetBounds();
            return scene.GetViewTransform().ToOutput(bounds.x, bounds.y, bounds.w, bounds.h);
        }

        Optional<Rect> FindGameRect(const Scene& scene, PoolString name, ITutorialHost& host) {
            const Optional<Rect> rect = host.GetTutorialRect(name);
            if (!rect.has_value()) {
                return {};
            }
            return scene.GetViewTransform().ToOutput(rect->x, rect->y, rect->w, rect->h);
        }

        Optional<Rect> FindWrittenRect(Scene& scene, const TutorialTarget& target, ITutorialHost& host, String& scratch) {
            if (!target.rect.Empty()) {
                return FindGameRect(scene, target.rect, host);
            }
            const bool onCanvas = !target.element.empty();
            if (!onCanvas && target.node.empty()) {
                return {};
            }
            const SceneNode* node = FindShownNode(scene, onCanvas ? target.canvas : target.node, scratch);
            if (node == nullptr) {
                return {};
            }
            return onCanvas ? FindElementRect(*node, target.element) : FindNodeRect(scene, *node);
        }

    }  // namespace

    Optional<Rect> FindTutorialTargetRect(Scene& scene, const TutorialTarget& target, ITutorialHost& host, String& scratch) {
        const Optional<Rect> found = FindWrittenRect(scene, target, host, scratch);
        // A hidden element and a closed popup have an empty rect; written so, a size that is not a number is no area either
        if (!found.has_value() || !(found->w > 0.0f && found->h > 0.0f)) {
            return {};
        }
        return found;
    }

}  // namespace BECore

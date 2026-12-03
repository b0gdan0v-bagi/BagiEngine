#include "TutorialTarget.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/UI/UICanvasComponent.h>

namespace BECore {

    namespace {

        constexpr char kElementSeparator = '/';

        /// The node at @p path when it can be seen: it is there and neither it nor an ancestor is hidden
        const SceneNode* FindShownNode(Scene& scene, StringView path, String& scratch) {
            const auto found = FindSceneNodeByPath(scene.GetRootNode(), path, scratch);
            if (!found.has_value()) {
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
            if (!canvas || !canvas->IsEnabled() || !canvas->_visible || !canvas->GetLayout().HasLayout()) {
                return {};
            }
            const UIElement* element = FindElementByPath(canvas->GetRoot(), path);
            if (element == nullptr) {
                return {};
            }
            const Rect& rect = element->rect;
            return canvas->GetLayout().GetResolved().transform.ToOutput(rect.x, rect.y, rect.w, rect.h);
        }

        /// The box around the node's rect as it is turned
        Optional<Rect> FindNodeRect(const Scene& scene, const SceneNode& node) {
            const auto transform = node.GetComponent<TransformComponent>();
            if (!transform || !(transform->_width > 0.0f) || !(transform->_height > 0.0f)) {
                return {};
            }
            // The first outline of a node with a sized transform is that rect
            const ScenePick::Quad quad = ScenePick::SelectionOutlines(scene, node).quads[0];
            Vec2 low = quad[0];
            Vec2 high = quad[0];
            for (const Vec2& corner : quad) {
                low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
                high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
            }
            return Rect{low.x, low.y, high.x - low.x, high.y - low.y};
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

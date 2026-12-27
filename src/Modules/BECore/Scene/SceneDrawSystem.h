#pragma once

#include <cstddef>

namespace BECore {

    class Scene;
    class SceneNode;
    struct SceneDrawList;

    /**
     * @brief The draw pass of a scene: a loop over the dense draw list.
     *
     * The list (SceneDrawList, a member of the scene) holds one entry per drawing component of a visible node, in draw order. Run() rebuilds
     * it when Scene::IsDrawListValid() is false, that is after a node was added, removed, moved, put on another layer or draw key, shown or
     * hidden, a component was added or removed, or the editor flags changed; a steady frame only loops. The rebuild orders an item per node
     * (BuildItems()), writes each node's rank (its index in the items) before any OnDraw() so a component can ask Scene::GetDrawRank() in
     * O(1), and then fills the entries from the items. The order is the one documented at Scene::Draw().
     *
     * The quad and the sprite are drawn by the system itself and read the fields of their components and of the node's box (NodeBox.h) at draw
     * time, so a change shows in the next draw with no event or setter hook (a quad or a sprite without a TransformComponent, a second one on
     * the node and a sprite without a texture draw nothing); every other component with IComponent::HasOnDraw() draws itself through IComponent::OnDraw(), at the place of
     * the component in its node.
     *
     * A quad or a sprite whose node box cannot touch the render output (with a rotation: a loose square about the pivot; sheared: the bounds of its corners) is not drawn: no
     * renderer call and no clip push for it. The test is against the output, so what lies in the bars of a letterbox is drawn, and an output
     * without a size culls nothing. OnDraw() is never culled: the system does not know what it draws.
     *
     * A node that is not drawn (SceneNode::IsDrawn()) or a hidden one (SceneNode::GetEditorFlags()) and everything below it keep their item and
     * their rank but have no entry; they still update.
     * A disabled component (IComponent::IsEnabled()) keeps its entry, which the loop passes over.
     *
     * A turned node, and a sprite that is mirrored (by its flips or the node's scale, not both), is drawn with DrawTransformedRect() /
     * DrawTransformedTexture() about the pivot of the node's box; a sheared box is drawn as the geometry of its corners (DrawGeometry()). The quad's or sprite's blend mode is set on the renderer
     * around that one draw only (ScopedBlendMode), so the next node and every OnDraw() see Alpha again.
     *
     * A ClipRectComponent clips its node and the subtree, whatever the layers of the nodes in it: each entry names its clip owner by index
     * into SceneDrawList::clips, which chain to the enclosing owners. While the loop goes from entry to entry the system pushes the owner's chain on the
     * renderer (outermost first, the owners' upright rects through the scene's view transform) and pops what no longer applies; the owner of a
     * disabled ClipRectComponent is left out of the chain. Nothing stays pushed when Run() returns.
     */
    class SceneDrawSystem {
    public:
        /// The deepest chain of nested clip owners that is applied; a deeper one loses its outermost clips
        static constexpr size_t kMaxClipDepth = 8;

        /// Draws @p scene, whose root node must exist. Nothing may add or remove nodes or components while this runs.
        static void Run(Scene& scene);

        /// Writes into @p list the items of @p root and the nodes below it in draw order, and the clip owners they name; the entries stay as they are
        static void BuildItems(SceneNode& root, SceneDrawList& list);
    };

}  // namespace BECore

#pragma once

#include <BECore/Math/Mat4.h>

namespace BECore {

    class Scene;
    class SceneNode;

    /// Where @p node, which is in no scene, will stand below a node that stands at @p above. Its own transform cannot say: the parts of a subtree are
    /// linked as it goes in, and one that answered before keeps the answer
    [[nodiscard]] Mat4 PlaceBelow(const Mat4& above, const SceneNode& node);

    /**
     * @brief Gets @p node, which is in no scene, and what is below it ready to go into @p scene, off the main thread where that can be
     * (IComponent::PrepareAttach())
     *
     * For code that makes its nodes at run time and can let them wait: asked every update until it is true, then Scene::InsertNode(). A node that
     * goes in without it, or before it is true, does the rest of the work as it is attached and first drawn. @p above is where the node will
     * stand: GetSpatialWorld() of its parent to be. On the control service's manual clock it is true at once with nothing made, since a replay must not
     * depend on how fast the machine is. Main thread; a call that starts nothing allocates nothing.
     */
    [[nodiscard]] bool PrepareSubtree(Scene& scene, const SceneNode& node, const Mat4& above = Mat4::Identity());

}  // namespace BECore

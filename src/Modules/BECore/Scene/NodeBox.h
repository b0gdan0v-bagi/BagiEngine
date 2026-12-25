#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class SceneNode;

    /// The values a node's box in scene space is made of: what a pass over many nodes reads without building the map of a NodeBox
    struct NodeBoxValues {
        Rect rect;  ///< the upright rect in scene units: the box scaled, not turned
        float rotationDegrees = 0.0f;
        Vec2 pivot;          ///< of the turn, a point of the rect from 0 to 1 on each axis
        bool flipX = false;  ///< the box is seen mirrored within the rect
        bool flipY = false;
        bool flat = false;     ///< the world gives the box no area (a scale of zero): nothing of it is drawn
        bool sheared = false;  ///< the box is a parallelogram that the rect and the turn only stand in for: FindNodeBox() has its corners
        Vec2 size;             ///< of the unscaled box
    };

    /**
     * @brief The values of the box of a node with @p transform and, when it has one, @p rect, in scene space
     *
     * The place, the turn and the scale are the transform's composed with its parents' (TransformComponent::GetWorldPlacement()). The size and
     * the pivot are the rect's; a node without one has a box of no size that turns about its position.
     */
    [[nodiscard]] inline NodeBoxValues ReadNodeBox(const TransformComponent& transform, const RectComponent* rect) {
        const TransformPlacement placement = transform.GetWorldPlacement(rect);
        return {.rect = {placement.corner.x, placement.corner.y, placement.size.x * placement.scale.x, placement.size.y * placement.scale.y},
                .rotationDegrees = placement.rotationDegrees,
                .pivot = placement.pivot,
                .flipX = placement.flipX,
                .flipY = placement.flipY,
                .flat = placement.IsFlat(),
                .sheared = placement.sheared,
                .size = placement.size};
    }

    /**
     * @brief Where the box of a node is in scene space. Code reads a node's geometry through this, not through the fields of its components.
     *
     * Box space has (0, 0) at the top left corner of the unturned, unscaled box, x right and y down, so the box is {0, 0, size.x, size.y} there.
     * It is a snapshot of values: it holds no node and does not follow a later change. A size that is zero or negative is reported as it is.
     */
    class NodeBox {
    public:
        using Corners = Array<Vec2, 4>;  ///< top left, top right, bottom right, bottom left, as box space names them

        /// The box as a plain rect, and a point in the space of that rect
        struct Unturned {
            Rect rect;
            Vec2 point;
        };

        /// The box @p upright turned by @p rotationDegrees (clockwise on the screen) about @p pivot, a point of the rect from 0 to 1 on each axis
        NodeBox(const Rect& upright, float rotationDegrees, Vec2 pivot);

        /// A box of @p size whose map is made already: @p boxToScene takes {0, 0, size.x, size.y} to where it stands, @p upright is it as a rect that is not turned
        NodeBox(Vec2 size, const Rect& upright, const Affine2D& boxToScene) : _size(size), _upright(upright), _boxToScene(boxToScene) {}

        /// The unscaled size
        [[nodiscard]] Vec2 GetSize() const {
            return _size;
        }

        /// The box scaled but not turned, placed so that the pivot is where the scene has it
        [[nodiscard]] const Rect& GetUprightRect() const {
            return _upright;
        }

        /// True where the box has no area in the scene (a scale of zero): nothing of it is drawn or hit
        [[nodiscard]] bool IsFlat() const {
            return !_boxToScene.Inverse().has_value();
        }

        /// True for a box that is only moved: a test then works in scene coordinates against the upright rect, with no inverse and so no rounding of the edges
        [[nodiscard]] bool IsUpright() const {
            return _boxToScene.IsTranslation();
        }

        [[nodiscard]] const Affine2D& GetBoxToScene() const {
            return _boxToScene;
        }

        /// `nullopt` when the map cannot be inverted
        [[nodiscard]] Optional<Affine2D> GetSceneToBox() const {
            return _boxToScene.Inverse();
        }

        /// The corners in scene space
        [[nodiscard]] Corners GetCorners() const;

        /// The smallest unturned rect in scene space around the corners
        [[nodiscard]] Rect GetBounds() const;

        /**
         * @brief What a point test needs: the rect to test against and @p scenePoint in the same space
         *
         * Scene space and the upright rect for an upright box, box space otherwise; `nullopt` when the map cannot be inverted, where no point is in the box.
         * Whether the edges belong to the box is the caller's rule.
         */
        [[nodiscard]] Optional<Unturned> Unturn(Vec2 scenePoint) const;

    private:
        Vec2 _size;
        Rect _upright;
        Affine2D _boxToScene;
    };

    /// The transform the position of @p node is measured from: that of the nearest node above that has one, or null
    [[nodiscard]] const TransformComponent* FindTransformAbove(const SceneNode& node);

    /// The box of @p node, `nullopt` for a node without a TransformComponent (a RectComponent alone places nothing)
    [[nodiscard]] Optional<NodeBox> FindNodeBox(const SceneNode& node);

    /// @name Writes of a box, in the node's own values (what its file holds)
    /// @{

    /**
     * @brief Gives @p node the box @p rect, whose position is in the parent's space (the scene's for a node with no transform above it): a
     * TransformComponent takes the position and a RectComponent the size, each added when the node has none
     *
     * An existing transform keeps its rotation and scale and an existing rect its pivot.
     * @return the transform of the node
     */
    IntrusivePtr<TransformComponent> AddNodeBox(SceneNode& node, const Rect& rect);

    /// `nullopt` for a node without a TransformComponent
    [[nodiscard]] Optional<Vec2> GetNodeSize(const SceneNode& node);

    /// Writes the RectComponent of the node. No component is added, so loaded content keeps its form
    /// @return false, with nothing changed, for a node without a TransformComponent or without a RectComponent
    bool SetNodeSize(SceneNode& node, Vec2 size);

    /// The pivot of the rotation and the scale, a point of the box from 0 (left, top) to 1 (right, bottom) on each axis; `nullopt` for a node without a TransformComponent
    [[nodiscard]] Optional<Vec2> GetNodePivot(const SceneNode& node);

    /// Written where SetNodeSize() writes
    /// @return false where SetNodeSize() does
    bool SetNodePivot(SceneNode& node, Vec2 pivot);

    /// @}

}  // namespace BECore

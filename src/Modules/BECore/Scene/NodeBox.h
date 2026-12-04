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
        Rect rect;  ///< the unturned box in scene units
        float rotationDegrees = 0.0f;
        Vec2 pivot;  ///< of the turn, a point of the rect from 0 to 1 on each axis
    };

    /**
     * @brief The values of the box of a node with @p transform and, when it has one, @p rect, in scene space
     *
     * The position and the turn are the transform's composed with its parents' (TransformComponent::GetWorldPlacement()). The size and the
     * pivot are the rect's; a node without one has a box of no size that turns about its position.
     */
    [[nodiscard]] inline NodeBoxValues ReadNodeBox(const TransformComponent& transform, const RectComponent* rect) {
        const TransformPlacement placement = transform.GetWorldPlacement();
        const Vec2 size = rect != nullptr ? rect->GetSize() : Vec2{};
        const Vec2 pivot = rect != nullptr ? rect->GetPivot() : Vec2{};
        return {{placement.corner.x, placement.corner.y, size.x, size.y}, placement.rotationDegrees, pivot};
    }

    /**
     * @brief Where the box of a node is in scene space. Code reads a node's geometry through this, not through the fields of its components.
     *
     * Box space has (0, 0) at the top left corner of the unturned box, x right and y down in scene units, so the box is {0, 0, size.x, size.y} there.
     * It is a snapshot of values: it holds no node and does not follow a later change. A size that is zero or negative is reported as it is.
     */
    class NodeBox {
    public:
        using Corners = Array<Vec2, 4>;  ///< top left, top right, bottom right, bottom left of the unturned box

        /// The box as a plain rect, and a point in the space of that rect
        struct Unturned {
            Rect rect;
            Vec2 point;
        };

        /// The box @p upright turned by @p rotationDegrees (clockwise on the screen) about @p pivot, a point of the rect from 0 to 1 on each axis
        NodeBox(const Rect& upright, float rotationDegrees, Vec2 pivot);

        /// A box whose map is made already: @p boxToScene takes the box {0, 0, upright.w, upright.h} to where it stands
        NodeBox(const Rect& upright, const Affine2D& boxToScene) : _upright(upright), _boxToScene(boxToScene) {}

        /// The unscaled size
        [[nodiscard]] Vec2 GetSize() const {
            return {_upright.w, _upright.h};
        }

        /// The box without its turn, placed so that the pivot is where the scene has it
        [[nodiscard]] const Rect& GetUprightRect() const {
            return _upright;
        }

        /// True without a turn: a test then works in scene coordinates against the upright rect, with no inverse and so no rounding of the edges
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
         * Scene space and the upright rect for an upright box, box space for a turned one; `nullopt` when the map cannot be inverted, where no point is in the box.
         * Whether the edges belong to the box is the caller's rule.
         */
        [[nodiscard]] Optional<Unturned> Unturn(Vec2 scenePoint) const;

    private:
        Rect _upright;
        Affine2D _boxToScene;
    };

    /// The box of @p node, `nullopt` for a node without a TransformComponent (a RectComponent alone places nothing)
    [[nodiscard]] Optional<NodeBox> FindNodeBox(const SceneNode& node);

    /// @name Writes of a box, in the node's own values (what its file holds)
    /// @{

    /**
     * @brief Gives @p node the box @p rect, whose position is in the parent's space (the scene's for a node with no transform above it): a
     * TransformComponent takes the position and a RectComponent the size, each added when the node has none
     *
     * An existing transform keeps its rotation and an existing rect its pivot.
     * @return the transform of the node
     */
    IntrusivePtr<TransformComponent> AddNodeBox(SceneNode& node, const Rect& rect);

    /// `nullopt` for a node without a TransformComponent
    [[nodiscard]] Optional<Vec2> GetNodeSize(const SceneNode& node);

    /// Writes the RectComponent of the node. No component is added, so loaded content keeps its form
    /// @return false, with nothing changed, for a node without a TransformComponent or without a RectComponent
    bool SetNodeSize(SceneNode& node, Vec2 size);

    /// The pivot of the rotation, a point of the box from 0 (left, top) to 1 (right, bottom) on each axis; `nullopt` for a node without a TransformComponent
    [[nodiscard]] Optional<Vec2> GetNodePivot(const SceneNode& node);

    /// Written where SetNodeSize() writes
    /// @return false where SetNodeSize() does
    bool SetNodePivot(SceneNode& node, Vec2 pivot);

    /// @}

}  // namespace BECore

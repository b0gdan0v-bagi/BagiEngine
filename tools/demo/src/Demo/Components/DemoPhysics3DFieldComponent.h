#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>
#include <EASTL/utility.h>
#include <cstdint>

namespace BECore::InputEvents {
    struct ActionEvent;
}  // namespace BECore::InputEvents

namespace BECore::Demo {

    /**
     * @brief Pours balls, crates, capsules and crystals into a 3D field: a portion where a left press lands, and one over the middle of the field at
     * DemoPhysics3DNames::portionAction
     *
     * It is the pointer target of the node it stands on and of every mesh or model of that node and below (`Scene/Spatial/CLAUDE.md`, "Pointer
     * targets"), so the node carries a plane under the terrain and holds the terrain, the walls and the objects as children: a press lands wherever
     * the picture shows any of them. The node stands at the scene's origin, so a position in the scene is a position in the node.
     *
     * The point of a press is the ray of the scene's view camera through the pointer cut with the plane `y = groundHeight` (about the height of the
     * terrain, which a ray cannot be cut with exactly), **floored to whole units**: where an object starts must be the same bits on every platform, and
     * this module is compiled with floating-point contraction (Physics/CLAUDE.md, "Determinism"). The objects start at `y = spawnHeight` over that point, so
     * they land near what the pointer showed: a plane at the starting height would put the point of a tilted camera several metres off. A ray that does not
     * reach the plane, and a press of another button, are not taken. Objects drop one at a time on the fixed steps,
     * each a child of the node made from a node file, so no Save writes them; the kind and the place about the point cycle by tables of whole numbers
     * (no random numbers), the places a metre apart so that none starts inside the one before. Past `maxObjects` the oldest goes.
     */
    class DemoPhysics3DFieldComponent : public PointerTarget3DComponent {
        BE_CLASS(DemoPhysics3DFieldComponent, ICON = circle - dot, CATEGORY = logic)
    public:
        DemoPhysics3DFieldComponent() = default;
        ~DemoPhysics3DFieldComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("Objects of one press")) int32_t _portion = 12;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("Most objects in the field; the oldest goes")) int32_t _maxObjects = 60;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The height, in metres, at which objects start")) float _spawnHeight = 7.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The height, in metres, of the plane that the pointer's ray is cut with")) float _groundHeight = 0.5f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The farthest from the middle, in metres, that an object starts on X and on Z: inside the walls")) float _reach = 5.0f;

        /// Replaces the loader of the node files, which reads them through the FileSystem by default; before the first object is made
        void UseNodeLoader(NodeFileLoader loader) {
            _loader = eastl::move(loader);
        }

        /// Asks for a portion over @p point (x and z in metres, floored by the caller)
        void Pour(Vec2 point);

        /// The point of the plane `y = groundHeight` under the pointer at @p outputX, @p outputY (output pixels), floored to whole metres; empty when the scene
        /// has no view camera or has not drawn, or the ray does not go down to the plane
        [[nodiscard]] Optional<Vec2> FindPointUnder(float outputX, float outputY) const;

    protected:
        void OnTargetAttached() override;
        bool OnPointerPress(const PointerEvent& event) override;

    private:
        void OnAction(const InputEvents::ActionEvent& e);
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& e);
        void DropObject();
        void RemoveOverCap();

        NodeFileLoader _loader;
        Vec2 _point;
        int32_t _waiting = 0;    // objects asked for and not dropped yet
        int32_t _poured = 0;     // objects dropped since none waited: picks the kind and the place of the next one
        int32_t _stepsLeft = 0;  // fixed steps before the next object may drop
    };

}  // namespace BECore::Demo

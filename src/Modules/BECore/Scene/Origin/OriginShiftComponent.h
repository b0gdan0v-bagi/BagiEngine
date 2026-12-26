#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * @brief Asks for the origin of its scene to follow its node, a camera or a player (`Scene/Origin/CLAUDE.md`); the first enabled one of a scene wins
     *
     * Also how a script converts between scene positions and places.
     */
    class OriginShiftComponent : public IComponent {
        BE_CLASS(OriginShiftComponent, ICON = focus, CATEGORY = logic)
    public:
        OriginShiftComponent() = default;
        ~OriginShiftComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        void OnAttached() override;
        void OnDetached() override;

        BE_CPP_ONLY("a script reads the field shiftDistance") [[nodiscard]] float GetShiftDistance() const {
            return _shiftDistance;
        }

        /// Scene::GetOrigin(); zero for a component in no scene, as for the two below
        BE_FUNCTION [[nodiscard]] Vec3d GetOrigin() const;
        BE_FUNCTION [[nodiscard]] Vec3 ToScene(const Vec3d& place) const;
        BE_FUNCTION [[nodiscard]] Vec3d ToPlace(const Vec3& position) const;

        /// How far from zero, horizontally and in world units, the node may get before the origin moves under it; 0 is off
        BE_REFLECT_FIELD float _shiftDistance = 1024.0f;

    private:
        Scene* _scene = nullptr;  // set while registered
    };

}  // namespace BECore

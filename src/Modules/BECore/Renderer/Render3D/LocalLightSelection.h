#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Frustum.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// @p light as the lit shader reads it. An inner angle not below the outer one is held just below it: a hard edge at the outer angle
    [[nodiscard]] LocalLightData ToLocalLightData(const LocalLight& light);

    /**
     * @brief Chooses the local lights of one 3D picture and, of those, the lights of each object. Needs no device.
     *
     * The picture gets at most kMaxLocalLights. A light without light to give (intensity, colour or range) or whose range misses the view is
     * left out; over the cap those nearest to the camera stay, then the brighter, then the earlier in the list. The chosen keep the order of the
     * list, and an index of an object's choice is a place in PictureLights().
     *
     * An object gets at most kMaxLightsPerObject of them: those whose range reaches its box, over the cap those that give the most at the point
     * of the box nearest to the lamp (a spot's cone is not counted: the rest of the box may be in it), then the earlier.
     *
     * Members keep their capacity, so a choice over sizes already seen allocates nothing.
     */
    class LocalLightSelection {
    public:
        /// Begins a picture seen through @p view from @p eye
        void ChoosePicture(Span<const LocalLight> lights, const Frustum& view, const Vec3& eye);

        [[nodiscard]] Span<const LocalLightData> PictureLights() const {
            return {_data.data(), _count};
        }
        /// How many lights in view got no place in the picture
        [[nodiscard]] uint32_t DroppedLights() const {
            return _dropped;
        }

        /// The lights of an object in @p box (world space)
        [[nodiscard]] ObjectLights ChooseForBox(const Aabb& box);
        /// The lights of an object without a box: every light of the picture may reach it, and each is measured at @p origin
        [[nodiscard]] ObjectLights ChooseAt(const Vec3& origin);
        /// How many of the choices since ChoosePicture() had more than kMaxLightsPerObject lights to choose from
        [[nodiscard]] uint32_t LimitedObjects() const {
            return _limited;
        }

    private:
        /// A light in view while the picture's are chosen
        struct Candidate {
            uint32_t index = 0;       ///< in the list
            float distance = 0.0f;    ///< from the camera to the sphere it lights
            float brightness = 0.0f;  ///< the largest channel of its linear colour times the intensity
        };

        /// What the choice of an object needs of a picture light
        struct Reach {
            Vec3 position;
            float range = 0.0f;
            float brightness = 0.0f;
        };

        /// A picture light while an object's are chosen
        struct Scored {
            float contribution = 0.0f;
            uint8_t index = 0;
        };

        [[nodiscard]] ObjectLights Take(Span<Scored> scored);

        Vector<Candidate> _candidates;
        Array<LocalLightData, kMaxLocalLights> _data{};
        Array<Reach, kMaxLocalLights> _reach{};
        uint32_t _count = 0;
        uint32_t _dropped = 0;
        uint32_t _limited = 0;
    };

}  // namespace BECore

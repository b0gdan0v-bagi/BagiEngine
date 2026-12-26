#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Frustum.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/Decal.h>
#include <BECore/Renderer/Render3D/LocalLightSelection.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// One instanced draw: a run of DecalBatches::Instances() that binds the same
    struct DecalDraw {
        ITexture* texture = nullptr;               ///< null: white, as every map below
        ITexture* normalMap = nullptr;             ///< a decal without one has a scale of 0
        ITexture* metallicRoughnessMap = nullptr;  ///< as Material
        SurfaceWraps wraps;                        ///< of the three; the other two are those of no map
        BlendMode blend = BlendMode::Alpha;
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
    };

    /**
     * @brief Turns the decals of a Scene3D into one array of DecalInstanceData and the instanced draws over it. Needs no device.
     *
     * A decal is left out when its box has no volume or is not a finite one, when the box misses the view, or when all of it is farther from
     * the camera than its `drawDistance`.
     *
     * The order is by ascending Decal::order. Within one order the decals that bind the same (textures, wraps, blend) are gathered, in the
     * order each such group first appears in the list, list order within a group; neighbours that bind the same are one draw, of one order or
     * of two.
     *
     * The lists keep their capacity, so a build of no more decals than one before allocates nothing.
     */
    class DecalBatches {
    public:
        /**
         * @param view what the picture looks through; none: nothing is culled by it, though a draw distance still holds
         * @param eye the camera's place
         * @param lights the choice of the picture's local lights, made (ChoosePicture()), for the lights of each box; null: they take none
         */
        void Build(Span<const Decal> decals, const Optional<Frustum>& view, const Vec3& eye, LocalLightSelection* lights);

        /// In draw order
        [[nodiscard]] Span<const DecalInstanceData> Instances() const {
            return {_instances.data(), _instances.size()};
        }
        [[nodiscard]] Span<const DecalDraw> Draws() const {
            return {_draws.data(), _draws.size()};
        }

    private:
        /// A decal that is drawn
        struct Entry {
            int32_t order = 0;
            uint32_t index = 0;       ///< in the list
            uint32_t groupFirst = 0;  ///< the index of the first decal of its order that binds what it does
            Aabb bounds;              ///< of its box, world space
            Array<Vec4, 3> toLocal{};
        };

        /// Gathers `_entries` into the draw order
        void Sort(Span<const Decal> decals);

        Vector<Entry> _entries;
        Vector<DecalInstanceData> _instances;
        Vector<DecalDraw> _draws;
        /// SrgbToLinear() of every byte, since a tint is converted for every decal of every frame and the function takes a power
        Array<float, kSrgbByteValues> _srgbToLinear = MakeSrgbToLinearTable();
    };

}  // namespace BECore

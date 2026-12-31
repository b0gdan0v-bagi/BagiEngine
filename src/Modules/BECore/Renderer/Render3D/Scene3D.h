#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/AmbientOcclusion.h>
#include <BECore/Renderer/Render3D/Billboard.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/Decal.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Renderer/Render3D/ScreenReflections.h>
#include <BECore/Renderer/Render3D/Wind3D.h>
#include <BECore/Types/Types.h>
#include <limits>

namespace BECore {

    /// One mesh drawn with a material at a place
    struct MeshInstance {
        Mesh* mesh = nullptr;  ///< not owned; alive during Renderer3D::Render()
        Material material;
        Mat4 model;  ///< model to world
        /// The pose of a skinned mesh: the matrix of each of its joints, from the mesh at rest to the model, which `model` follows. At least
        /// Mesh::JointCount() of them; not read for a static mesh. Not owned; alive and unchanged during Renderer3D::Render().
        Span<const Mat4> joints{};
        /// A box in the space of `model` that holds the mesh in every pose it is drawn in, which WorldBounds() takes instead of asking the mesh:
        /// a skinned mesh's own box is one per joint, placed by `joints` at every call. None: the mesh's own
        Optional<Aabb> bounds{};
        /// The share of the pixels it keeps, by a screen pattern, in [-1, 1] (beyond is the end): 0 solid; t above 0 coming in, keeps the
        /// pixels below t; -t going out, keeps those at or above t, so two instances with t and -t share every pixel between them. Not finite
        /// is 0. The shadow map takes only the side with the larger share (t >= 0.5 the incoming one, else the outgoing); a material with a
        /// shader of its own cannot fade and is drawn by that side alone, whole
        float fade = 0.0f;
        /// Names this thing from picture to picture, so that its own movement (`model` and the pose) gets motion vectors; one instance of a picture
        /// each. 0: none, the camera's motion alone
        uint64_t motionId = 0;
        /// Scene3D::decals are laid over it, when it is opaque or cut out: a see-through instance takes none either way
        bool receiveDecals = true;
    };

    /// The MeshInstance::motionId of part @p part of the thing that @p owner, above 0, names: two different pairs give two different ids
    [[nodiscard]] constexpr uint64_t MakeMotionId(uint32_t owner, uint32_t part) {
        return (uint64_t{owner} << std::numeric_limits<uint32_t>::digits) | part;
    }

    /// The box of @p instance in the space of its `model`, in its pose: the one it names, else its mesh's; none without a mesh, or when neither
    /// has one (Mesh::GetBounds()). Allocates nothing
    [[nodiscard]] inline Optional<Aabb> LocalBounds(const MeshInstance& instance) {
        if (instance.mesh == nullptr) {
            return std::nullopt;
        }
        return instance.bounds ? instance.bounds : instance.mesh->GetBounds(instance.joints);
    }

    /// LocalBounds() in the world
    [[nodiscard]] inline Optional<Aabb> WorldBounds(const MeshInstance& instance) {
        const Optional<Aabb> bounds = LocalBounds(instance);
        if (!bounds) {
            return std::nullopt;
        }
        return TransformBounds(instance.model, *bounds);
    }

    /// The lights of one 3D picture, for whoever hands them to another; the defaults are those of a Scene3D
    struct Lights3D {
        DirectionalLight light;
        Ambient ambient;
    };

    /// Which moment a picture is of, for what one picture takes from the pictures before it: the motion vectors and what stands on them. The
    /// previous picture is that of the previous moment: what was drawn last under another key. A changed cut or size, another device, a
    /// picture with nothing to draw and one that needs no motion vectors forget it
    struct TemporalFrame {
        /// The key of the moment drawn: pictures of one key read the same previous moment, so the same scene gives the same picture however
        /// often it is drawn; a new key makes what was drawn last the previous one. None: Renderer3D counts its own Render() calls
        Optional<uint64_t> frame;
        uint64_t cut = 0;  ///< a value that differs from the last picture's drops what was remembered, as after a jump of the camera
        /// The time of the moment drawn, in seconds on any clock that only grows: by it the motion blur makes of the motion since the previous
        /// moment a streak that does not follow the frame rate (MakeMotionBlurShutter()). None: the two count as kMotionBlurReferenceInterval
        /// apart, and the streak follows the frame rate. A moment drawn again keeps the time it was first drawn with
        Optional<double> seconds;
    };

    /**
     * @brief Everything one 3D pass draws: a camera, the lights, the instances, the instance sets and the billboards.
     *
     * The list order is not the draw order: instances with an opaque tint or an alpha cutoff are drawn first, gathered by mesh and what their
     * material binds (InstanceBatches), then those with a tint alpha below 255 and no cutoff in list order. So an instance whose texels are
     * translucent and that must keep its place in the list needs a tint alpha below 255, or a material that keeps the list order
     * (MaterialResource::KeepsListOrder()).
     *
     * Instances of a skinned mesh are grouped by the same rules, so a crowd of one character is one draw in as many poses. Those next to each
     * other in the list that name the same joints (the meshes of one character) send them to the GPU once.
     *
     * The billboards are drawn far to near across all groups, hidden by what is nearer and hiding nothing. They come after every opaque instance;
     * the translucent ones keep their list order among themselves, and a billboard is drawn before the first of them that is nearer to the camera
     * than it (by the centre of its box along the view), else after the last one. So smoke behind glass shows through it and smoke in front
     * covers it.
     *
     * The instance sets are drawn group by group before the instances of the list, in the order of `instanceSets`.
     *
     * With a decal in view over something that takes it, what takes decals is drawn first, the decals over it, and then everything else. With
     * screen-space reflections in the picture what is see-through, billboards included, is drawn last, over them.
     */
    struct Scene3D {
        Camera3D camera;
        DirectionalLight light;
        Ambient ambient;
        /// The sky as light for the instanced lit shaders, in place of `ambient`, and as the background of the lit pass (`Environment3D::showSky`);
        /// none: the flat `ambient` and the clear colour (an environment Renderer3D finds unusable counts as none, with one warning).
        /// `EnvironmentComponent` fills it. It reaches the instanced lit pipelines (the plain, surface and skinned ones), as `fog` does: its texture is at the last numbered slot of each, the white
        /// texture standing in when there is none. A material's own shader gets the numbers when it declares that part of the Frame block, and the texture when it declares `environmentMap`
        Optional<Environment3D> environment;
        /// The fog the instanced lit shaders fade into; the default draws none
        Fog3D fog;
        /// Bends the instances that carry a bend (InstanceBatches::Bend()); the default is still
        Wind3D wind;
        /// Point and spot lights; the renderer chooses which of them the picture and each instance take (LocalLightSelection). They reach the
        /// lit pass and the decals alone and cast no shadow
        Vector<LocalLight> localLights;
        Vector<MeshInstance> instances;
        Vector<InstanceSet> instanceSets;
        Vector<BillboardGroup> billboardGroups;
        /// Darkens the ambient light where geometry is close around a point, on the instanced lit shaders; the default is off and costs nothing
        AmbientOcclusionSettings ambientOcclusion;
        /// What follows the 3D pass; the default draws the pass straight into the output
        PostSettings post;
        /// The share of the output's width and height that the 3D picture is drawn at before it is stretched over the output: above 0 and below
        /// 1; any other value is the whole size. A scaled picture replaces what the output held before the pass, as a tonemap does
        float renderScale = 1.0f;
        /// The most samples along the squeezed axis that the textures of meshes are read with (TextureSampling::anisotropy): 1 is off. The
        /// renderer lowers it to what the device can
        uint32_t anisotropy = 1;
        /// A detiled layer of the stock `Terrain` family is read three times a pixel; false reads it twice, in a cheaper form
        bool fullTerrainDetiling = true;
        TemporalFrame temporal;
        /// Boxes that lay a material over what takes decals (MeshInstance::receiveDecals, InstanceSet::receiveDecals) inside them, in the order of
        /// Decal::order; they cast and take no shadow of their own
        Vector<Decal> decals;
        /// What smooth opaque surfaces reflect of the picture itself (ScreenReflectionPass); read only with a tonemap, the default is off and
        /// costs nothing
        ScreenReflectionSettings screenReflections;
    };

}  // namespace BECore

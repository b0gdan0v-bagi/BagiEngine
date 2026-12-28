#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cstdint>

namespace BECore {

    class MaterialResource;

    /// The passes that draw an instance: the bits of one element of the visibility of InstanceBatches::Build()
    inline constexpr uint8_t kDrawnInPicture = 1;
    inline constexpr uint8_t kDrawnInShadowMap = 2;

    /// One instanced draw: a run of InstanceBatches::Instances() that shares what the pass binds
    struct InstanceBatch {
        Mesh* mesh = nullptr;
        ITexture* texture = nullptr;  ///< null: the instances have none; a shadow draw has one only for a `cutout`
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
        ITexture* normalMap = nullptr;   ///< as `texture`, but always null in a shadow draw, as every map below
        bool surface = false;            ///< a surface material (Material); always false in a shadow draw
        CullMode cull = CullMode::Back;  ///< the faces every pass drops (InstanceBatches::CullOf())
        bool skinned = false;            ///< the mesh is: its instances read Joints() from params.x on
        /// The material content whose pipeline or parameter block the draw takes (MaterialResource::HasOwnPipeline()), null for what the
        /// surface pipelines do; always null in a shadow draw
        const MaterialResource* material = nullptr;
        ITexture* metallicRoughnessMap = nullptr;  ///< as `normalMap`
        ITexture* occlusionMap = nullptr;          ///< as `normalMap`
        ITexture* emissiveMap = nullptr;           ///< as `normalMap`
        /// The shadow is cut out by `texture`, as the surface is by its alpha cutoff; false for a skinned mesh and a material with a shader of
        /// its own, which cast solid
        bool cutout = false;
        /// The wind bends it, so its shadow takes a depth shader of the wind; said of the binding of an instance set alone (InstanceSetDraws)
        bool sways = false;
        /// Each instance keeps a share of its pixels: by its distance (InstanceSet::fade, in both passes; said as `sways` is) or by its own
        /// value (MeshInstance::fade, in the lit pass alone)
        bool fades = false;
        SurfaceWraps wraps;  ///< of the maps above; a shadow draw keeps that of `texture` for a `cutout` alone
        /// Opaque instances that take no decal (MeshInstance::receiveDecals), in a build that tells them apart; false in every other draw. So a
        /// draw that reaches past TranslucentBegin() never has it set, and its instances before that take decals
        bool refusesDecals = false;
    };

    /// The instances from `first` up to `end` of the array a pass draws from; none when `end` is not past `first`
    struct InstanceRange {
        uint32_t first = 0;
        uint32_t end = 0;

        [[nodiscard]] bool Empty() const {
            return end <= first;
        }
    };

    /// The instances of @p draw before the see-through ones, which begin at @p translucentBegin (InstanceBatches::TranslucentBegin()): a run of
    /// one binding may reach into them
    [[nodiscard]] inline InstanceRange OpaquePart(const InstanceBatch& draw, uint32_t translucentBegin) {
        return {draw.firstInstance, std::clamp(translucentBegin, draw.firstInstance, draw.firstInstance + draw.instanceCount)};
    }

    /// The instances of @p draw from @p translucentBegin on
    [[nodiscard]] inline InstanceRange SeeThroughPart(const InstanceBatch& draw, uint32_t translucentBegin) {
        return {OpaquePart(draw, translucentBegin).end, draw.firstInstance + draw.instanceCount};
    }

    /**
     * @brief Turns the instances of a Scene3D into one array of InstanceData and the instanced draws over it. Needs no device.
     *
     * Instances without a mesh are left out. Those with an opaque tint or an alpha cutoff come first, gathered by mesh, within a mesh by cull mode
     * (so that the shadow pass has one draw for each), within that the solid ones before the cut-out ones (InstanceBatch::cutout,
     * so that the solid ones stay one shadow draw) and then by (texture, maps, wraps, surface, material): meshes, cull modes and groups each in the
     * order of their first instance, list order within a group. The others follow in list order, so that blending sees the order of the list: so
     * does every instance of a material that keeps it (MaterialResource::KeepsListOrder()), whatever its tint. A material counts only when its
     * draws need their own pipeline or block.
     *
     * The order is that of the whole list, kept between builds and made again only when the sequence of what decides it changed (mesh, texture,
     * maps, wraps, surface, material, cull mode, opaque, cutout). The data and the draws are written at every build from the instances a pass draws, so
     * a build in which only they, their values or the joint matrices changed allocates nothing. When both passes draw the same instances they share one
     * run of Instances(), else those of the shadow pass follow those of the lit one.
     *
     * An instance with a fade (MeshInstance::fade) whose material can fade is a surface one of a draw apart, which carries its share in
     * InstanceData::pbr.w (EncodeInstanceFade()); PassesOf() says which passes the caller's visibility may give it.
     *
     * The instances that keep the list order are the last of the lit pass, and TranslucentInstances() says which each is, so that a caller can
     * put draws of its own between two of them.
     *
     * The joint matrices of the skinned instances some pass draws are copied into one array, a span once for those that follow each other in the
     * list with it, and InstanceData::params.x says where an instance's own begin. A skinned instance is always a surface one.
     */
    class InstanceBatches {
    public:
        /**
         * @param visibility empty, so that both passes draw every instance (and the build takes its shorter path, with no test per instance),
         * or per instance of the list the passes that draw it (kDrawnInPicture, kDrawnInShadowMap)
         * @param lights empty, so that no instance takes a local light, or per instance of the list those it takes
         * @param tellsDecalReceivers the opaque instances without MeshInstance::receiveDecals are drawn apart (InstanceBatch::refusesDecals);
         * the shadow draws are the same either way
         * @return whether the order was made again
         */
        bool Build(Span<const MeshInstance> instances, Span<const uint8_t> visibility = {}, Span<const ObjectLights> lights = {}, bool tellsDecalReceivers = false);

        /// The passes MeshInstance::fade leaves @p instance in, bits of the visibility of Build(). With a pass of the shadow map (@p shadowed)
        /// it takes the side with the larger share alone; a material that cannot fade is drawn by that side alone
        [[nodiscard]] static uint8_t PassesOf(const MeshInstance& instance, bool shadowed);

        /// Whether an instance of @p material is drawn before what is see-through: its draws need not keep the order of the list, and its tint
        /// has an alpha of 255 or it has an alpha cutoff
        [[nodiscard]] static bool IsOpaque(const Material& material);

        /// The faces the lit pass drops of an instance of @p material, so the faces every other pass drops too: none of a `doubleSided` one,
        /// else what its material content says, else the back ones
        [[nodiscard]] static CullMode CullOf(const Material& material);

        /// What the lit pass binds for an instance of @p mesh and @p material: a batch without instances, as a build of such instances makes it
        [[nodiscard]] static InstanceBatch BindingOf(Mesh& mesh, const Material& material);
        /// The InstanceData a build writes for @p instance when it takes no local light and its mesh no pose: for a caller that keeps instances in
        /// a buffer of its own (InstanceSet)
        [[nodiscard]] static InstanceData MakeData(const MeshInstance& instance);
        /**
         * @brief Gives @p data of a static mesh a bend, so that the wind of the scene moves it; it takes no local light then
         *
         * A point at the height `h` above @p root moves as `bend * h * h` times the wind (WindOffset()). Whoever keeps the data in an
         * InstanceSet names the reach in InstanceGroup::sway. A @p bend not above 0 or not finite leaves @p data as it is
         *
         * @param bend per metre
         * @param root the foot of the plant in the world, the same for every mesh of it
         * @param phase the plant's own turn of the sway, 0 to 1
         */
        static void Bend(InstanceData& data, float bend, const Vec3& root, float phase);
        /**
         * @brief Names in @p data of a static mesh what a set that fades reads of each copy (InstanceSet::fade); it takes no local light then
         *
         * @param root the foot of the copy in the world, the same for every level and mesh of it: its distance is taken from there
         * @param size what the distances of the level borders are times for this copy; not above 0 or not finite is 1
         */
        static void Fade(InstanceData& data, const Vec3& root, float size);

        /// Writes which instance of the list each of Instances() is: element i that of Instances()[i]. @p visibility: what Build() was given.
        /// Not kept by a build, so a caller that needs it pays for it
        void ListIndices(Span<const uint8_t> visibility, Vector<uint32_t>& indices) const;

        /// In draw order; both lists of draws are runs of this one array
        [[nodiscard]] Span<const InstanceData> Instances() const {
            return {_data.data(), _data.size()};
        }
        /// Where in Instances() those of the lit pass that keep the list order begin; they reach to the last instance of the lit draws
        [[nodiscard]] uint32_t TranslucentBegin() const {
            return _translucentBegin;
        }
        /// The list index of each of them: element i is that of Instances()[TranslucentBegin() + i]
        [[nodiscard]] Span<const uint32_t> TranslucentInstances() const {
            return {_translucent.data(), _translucent.size()};
        }
        /// Runs of one mesh, texture, maps, wraps, surface, material, cull mode, cutout and InstanceBatch::refusesDecals
        [[nodiscard]] Span<const InstanceBatch> LitDraws() const {
            return {_litDraws.data(), _litDraws.size()};
        }
        /// Runs of one mesh and cull mode; those of a cutout also of one texture and its wrap
        [[nodiscard]] Span<const InstanceBatch> ShadowDraws() const {
            return {_shadowDraws.data(), _shadowDraws.size()};
        }
        /// The joint matrices of every skinned instance; empty without one
        [[nodiscard]] Span<const Mat4> Joints() const {
            return {_joints.data(), _joints.size()};
        }

    private:
        /// What of an instance decides its place. The pointers of an earlier build are compared, never followed.
        struct Key {
            Mesh* mesh = nullptr;
            ITexture* texture = nullptr;
            ITexture* normalMap = nullptr;
            ITexture* metallicRoughnessMap = nullptr;
            ITexture* occlusionMap = nullptr;
            ITexture* emissiveMap = nullptr;
            bool surface = false;
            CullMode cull = CullMode::Back;
            bool opaque = false;
            bool skinned = false;
            const MaterialResource* material = nullptr;
            bool cutout = false;
            bool fades = false;
            SurfaceWraps wraps;
            bool refusesDecals = false;

            bool operator==(const Key&) const = default;
        };

        /// Positions of `_order` next to each other whose lit draw binds the same, across the end of the opaque ones too; made with the order, so a frame only counts the drawn instances of each run
        struct Run {
            InstanceBatch draw;  ///< without its instances
            uint32_t begin = 0;
            uint32_t end = 0;
        };

        /// An opaque instance while the order is being made
        struct Gathered {
            Key key;
            uint32_t index = 0;       ///< in the list
            uint32_t meshFirst = 0;   ///< the first index of its mesh
            uint32_t cullFirst = 0;   ///< the first index of its mesh and cull mode
            uint32_t groupFirst = 0;  ///< the first index of its whole group
        };

        /// @p fades: of an instance with a fade its material carries out. @p refusesDecals: of one without receiveDecals, in a build that tells
        /// them apart; a key that is not opaque never says so
        [[nodiscard]] static Key KeyOf(Mesh* mesh, const Material& material, bool fades, bool refusesDecals);
        /// The draw of an instance of @p key, without its instances
        [[nodiscard]] static InstanceBatch DrawOf(const Key& key);
        [[nodiscard]] static InstanceData DataOf(const MeshInstance& instance, const Vec4& linearTint, uint32_t firstJoint, const ObjectLights& lights);
        [[nodiscard]] bool HasSameKeys(Span<const MeshInstance> instances, bool tellsDecalReceivers) const;
        void MakeOrder(Span<const MeshInstance> instances, bool tellsDecalReceivers);
        /// Fills `_joints` and says in `_firstJoints` where those of each instance of the list begin. @p kFiltered: leaves out the instances no
        /// pass draws, which @p visibility says; unfiltered, it is not read
        template <bool kFiltered>
        void GatherJoints(Span<const MeshInstance> instances, Span<const uint8_t> visibility);
        /// Writes `_data` and both lists of draws; @p kFiltered as for GatherJoints()
        template <bool kFiltered>
        void WriteDraws(Span<const MeshInstance> instances, Span<const uint8_t> visibility, Span<const ObjectLights> lights);
        /// Appends the data of @p instance, whose joint matrices begin at @p firstJoint
        void AddData(const MeshInstance& instance, uint32_t firstJoint, const ObjectLights& lights);
        /// Writes `_translucent`; @p kFiltered as for GatherJoints()
        template <bool kFiltered>
        void GatherTranslucent(Span<const uint8_t> visibility);
        /// Cuts `_order` into `_runs`
        void MakeRuns();
        /// Gives every element of `_gathered` the first indices of its groups
        void FindFirsts();

        Vector<Key> _keys;
        Vector<uint32_t> _order;    ///< the list indices of the instances with a mesh, in draw order
        uint32_t _opaqueCount = 0;  ///< where in `_order` those that keep the list order begin
        Vector<uint32_t> _translucent;
        uint32_t _translucentBegin = 0;
        Vector<Run> _runs;
        Vector<InstanceData> _data;
        Vector<InstanceBatch> _litDraws;
        Vector<InstanceBatch> _shadowDraws;
        Vector<Gathered> _gathered;
        Vector<Mat4> _joints;
        Vector<uint32_t> _firstJoints;  ///< by list index; 0 for a static instance
        uint32_t _skinnedCount = 0;     ///< the instances of the list with a skinned mesh, from the order; 0 skips the walk over the joints
        /// SrgbToLinear() of every byte, since a tint is converted for every instance of every frame and the function takes a power
        Array<float, kSrgbByteValues> _srgbToLinear = MakeSrgbToLinearTable();
    };

}  // namespace BECore

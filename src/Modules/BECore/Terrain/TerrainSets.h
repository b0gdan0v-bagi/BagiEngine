#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Terrain/TerrainChunkBuild.h>
#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Terrain/TerrainHeights.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <cstdint>

namespace BECore {

    class FrameCosts;
    class IGpuDevice;
    class TerrainComponent;

    /// Where the mesh of a chunk at one level is
    CORE_ENUM(TerrainLevelState, uint8_t,
              Absent,  ///< nobody asked for it
              Asked,   ///< a build in the background makes it
              Made)    ///< uploaded, or refused by the renderer, which is not asked again

    /// The chunk meshes of a tile made of one height field
    struct TerrainChunkSet {
        struct Level {
            IntrusivePtr<Mesh> mesh;
            TerrainLevelState state = TerrainLevelState::Absent;
        };

        IntrusivePtr<const TerrainHeights> heights;
        TerrainCut cut;
        Vector<Level> levels;                   // cut.grid.maxLevel + 1 of each chunk, in the order of cut.bounds
        uint32_t revision = 0;                  // of the component whose heights these are; 0: an empty set
        IntrusivePtr<TerrainChunkBuild> build;  // while some of its meshes are on the way

        [[nodiscard]] bool IsEmpty() const {
            return revision == 0;
        }
        [[nodiscard]] Level& At(const TerrainChunkLevel& chunk) {
            return levels[chunk.chunk * (size_t{cut.grid.maxLevel} + 1) + chunk.level];
        }
        void TakeCut(TerrainCut made);
    };

    class TerrainSets;

    /**
     * @brief The ground of a tile on its way into a scene: made in the background and uploaded before its component is attached
     * (SceneSpatialSystem::PrepareTerrain())
     *
     * Main thread. Dropping it gives up, whether the scene is there still or not: its meshes go, and a build that runs stops before its next chunk.
     */
    class TerrainPreparation {
    public:
        TerrainPreparation(PassKey<TerrainSets>, TerrainSets& sets, const Vec3& placement, IntrusivePtr<TerrainChunkBuild> build);
        ~TerrainPreparation();
        TerrainPreparation(const TerrainPreparation&) = delete;
        TerrainPreparation& operator=(const TerrainPreparation&) = delete;

        /// The ground, whose samples are taken once; its heights are null while it is not made, and for a height map that does not read
        [[nodiscard]] TerrainGround& GetGround() {
            return _ground;
        }
        [[nodiscard]] const TerrainGround& GetGround() const {
            return _ground;
        }

        /// Takes the ground and the cut once the build has made them; whether they are there
        bool TakeMade();

    private:
        friend class TerrainSets;

        TerrainSets* _sets;  // null once they are gone
        Vec3 _placement;     // where the tile will stand
        TerrainGround _ground;
        TerrainChunkSet _set;
        bool _isMade = false;
    };

    /**
     * @brief The chunk meshes of the TerrainComponents of one scene (`Terrain/CLAUDE.md`, "Drawing")
     *
     * Takes the meshes of a prepared tile as it joins. A Fill() that may wait has the others made by TerrainChunkBuild and draws what is there
     * meanwhile; any other makes each mesh it lacks itself. Meshes are let go when the tile leaves, when those of another revision of it take their
     * place, or by Release(). None of them waits for the GPU: a frame in flight keeps the buffers it reads (IGpuBuffer). The instances of the last
     * Fill() borrow the meshes, so they go at the same time.
     */
    class TerrainSets {
    public:
        /// The most bytes of background meshes uploaded in one frame, unless a single mesh is larger
        static constexpr size_t kMaxUploadBytesPerFrame = size_t{1} << 20;
        /// Tiles whose meshes are on the way at once, and as many preparations beside them: more would only hold memory while they wait for their upload
        static constexpr size_t kMaxBuilds = 4;

        /// The device to draw on; null when nothing can be drawn
        using FindDevice = FunctionRef<IGpuDevice*()>;
        /// Why something is not drawn, for the log
        using Report = FunctionRef<void(const String& reason)>;

        TerrainSets() = default;
        ~TerrainSets();
        TerrainSets(const TerrainSets&) = delete;
        TerrainSets& operator=(const TerrainSets&) = delete;

        /// @p ahead, which may be null, is taken for the meshes of the tile when its ground is that of @p component
        void Add(const TerrainComponent& component, UniquePtr<TerrainPreparation> ahead = {});
        void Remove(const TerrainComponent& component);

        /**
         * @brief Appends an instance for each chunk of every shown tile to @p instances, at the level its distance from @p eye asks
         *
         * A call that finds its meshes made allocates nothing. @p eye is not read without a device. @p waitFrame is the number of the frame when the
         * meshes may come in a later one: a chunk then has the nearest level it has, and a tile whose ground changed its old chunks, until the new
         * ones are there. Empty, the picture is exactly what is asked. @p costs, when not null, is given the tile each chunk is of.
         * @return whether a later frame shows more than this one
         */
        bool Fill(const Vec3& eye, FindDevice findDevice, Report report, Vector<MeshInstance>& instances, Optional<uint64_t> waitFrame = {}, FrameCosts* costs = nullptr);

        /// Whether another preparation may start now
        [[nodiscard]] bool MayPrepare() const;
        /// Takes @p build, which has started, for a tile that will stand at @p placement
        [[nodiscard]] UniquePtr<TerrainPreparation> Prepare(IntrusivePtr<TerrainChunkBuild> build, const Vec3& placement);
        /// Whether the ground is there, and with @p draws its meshes are uploaded; without it they are left out
        [[nodiscard]] static bool IsPrepared(TerrainPreparation& preparation, bool draws);

        /// Uploads what the builds of the tiles and of the preparations have made, the nearest to @p eye first, as far as the bytes of frame @p frame go
        void Upload(const Vec3& eye, FindDevice findDevice, Report report, uint64_t frame);

        /// Whether a shown tile has ground to draw
        [[nodiscard]] bool ShowsDrawable() const;

        /// Whether there are meshes to let go of
        [[nodiscard]] bool HoldsMeshes() const;

        /// Lets go of every mesh; the next Fill() makes them again
        void Release();

    private:
        struct Tile {
            const TerrainComponent* component = nullptr;
            TerrainChunkSet shown;
            TerrainChunkSet next;  // of a newer revision than `shown`, which it replaces as a whole
        };

        /// Meshes a tile lacks: one chunk of `shown`, or with none all of `next`
        struct Ask {
            size_t tile = 0;
            Optional<TerrainChunkLevel> chunk;
            float distance = 0.0f;  // from the eye
        };

        friend class TerrainPreparation;

        /// Starts builds of what _asks holds, the nearest first
        void StartBuilds(const Vec3& eye);
        void MakeMesh(IGpuDevice& device, const MeshData& data, TerrainChunkSet::Level& level, Report report);

        Vector<Tile> _tiles;                        // in the order their components registered
        Vector<TerrainPreparation*> _preparations;  // each takes itself out as it goes
        Vector<Ask> _asks;                          // scratch of Fill()
        uint64_t _uploadFrame = 0;                  // of the last Upload()
        size_t _uploadedBytes = 0;                  // in that frame
    };

}  // namespace BECore

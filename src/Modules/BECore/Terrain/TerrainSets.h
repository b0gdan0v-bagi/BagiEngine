#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    class FrameCosts;
    class IGpuDevice;
    class TerrainComponent;

    /**
     * @brief The chunk meshes of the TerrainComponents of one scene (`Terrain/CLAUDE.md`, "Drawing")
     *
     * A mesh is made at the first Fill() that asks its chunk for its level, and let go when the tile leaves, by the Fill() that finds another
     * revision of it, or by Release(). None of them waits for the GPU: a frame in flight keeps the buffers it reads (IGpuBuffer). The instances
     * of the last Fill() borrow the meshes, so they go at the same time.
     */
    class TerrainSets {
    public:
        /// The device to draw on; null when nothing can be drawn
        using FindDevice = FunctionRef<IGpuDevice*()>;
        /// Why something is not drawn, for the log
        using Report = FunctionRef<void(const String& reason)>;

        void Add(const TerrainComponent& component);
        void Remove(const TerrainComponent& component);

        /// Appends an instance for each chunk of every shown tile to @p instances, at the level its distance from @p eye asks. A call that
        /// finds its meshes made allocates nothing. @p eye is not read without a device. @p costs, when not null, is given the tile each chunk
        /// is of
        void Fill(const Vec3& eye, FindDevice findDevice, Report report, Vector<MeshInstance>& instances, FrameCosts* costs = nullptr);

        /// Whether a shown tile has ground to draw
        [[nodiscard]] bool ShowsDrawable() const;

        /// Whether there are meshes to let go of
        [[nodiscard]] bool HoldsMeshes() const;

        /// Lets go of every mesh; the next Fill() makes them again
        void Release();

    private:
        /// The mesh of a chunk at one level
        struct Level {
            IntrusivePtr<Mesh> mesh;
            bool isAsked = false;  // also when the renderer refused it, so as not to try at every fill
        };

        struct Tile {
            const TerrainComponent* component = nullptr;
            TerrainChunkGrid grid;
            Vector<Aabb> bounds;    // of each chunk in the space of the tile, row by row
            Vector<Level> levels;   // grid.maxLevel + 1 of each chunk, in the order of `bounds`
            uint32_t revision = 0;  // of the component, as cut; 0: not cut
        };

        /// Cuts a tile that is not cut into the chunks of its height field
        static void Cut(Tile& tile);
        /// Undoes Cut(), letting go of the meshes
        static void Drop(Tile& tile);

        Vector<Tile> _tiles;  // in the order their components registered
    };

}  // namespace BECore

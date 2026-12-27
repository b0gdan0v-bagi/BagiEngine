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
    class IRenderer;
    class TerrainComponent;

    /**
     * @brief The chunk meshes of the TerrainComponents of one scene (`Terrain/CLAUDE.md`, "Drawing")
     *
     * A mesh is made at the first Fill() that asks its chunk for its level, and kept until the tile leaves or takes another revision, or Release().
     * A frame in flight may still draw it, so it is destroyed only after IRenderer::WaitIdle(): by the next Fill(), or by the caller of Release().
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
        void Fill(IRenderer& renderer, const Vec3& eye, FindDevice findDevice, Report report, Vector<MeshInstance>& instances, FrameCosts* costs = nullptr);

        /// Whether a shown tile has ground to draw
        [[nodiscard]] bool ShowsDrawable() const;

        /// Whether there may be meshes a frame in flight draws from
        [[nodiscard]] bool HoldsMeshes() const;

        /// Lets go of every mesh; the next Fill() makes them again. The GPU must be idle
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

        /// Cuts the tile into the chunks of its height field, moving the meshes of the last cut to `_retired`
        void Cut(Tile& tile);
        void Retire(Tile& tile);

        Vector<Tile> _tiles;                  // in the order their components registered
        Vector<IntrusivePtr<Mesh>> _retired;  // no tile draws them any more, a frame in flight may
    };

}  // namespace BECore

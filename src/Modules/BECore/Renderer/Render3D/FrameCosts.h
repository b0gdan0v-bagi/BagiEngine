#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSetDraws.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// What a row of a FrameCosts report stands for
    CORE_ENUM(FrameCostKind, uint8_t, Model, Scatter, Mesh, Terrain, Particles)

    /// The passes of a frame that a report counts
    CORE_ENUM(FrameCostPass, uint8_t, Main, Shadow)

    /// One thing the draws of a frame come from, as whoever fills the Scene3D names it
    struct FrameCostSource {
        FrameCostKind kind = FrameCostKind::Mesh;
        String name;
        String node;       ///< the path of its node, of a model that of the first renderer named; empty without one
        PoolString model;  ///< the file of a model and of a scattered field, else empty
        uint32_t levels = 0;
    };

    /// What a pass asked the device for
    struct FrameCostDraws {
        uint64_t triangles = 0;
        uint32_t drawCalls = 0;
    };

    struct FrameCostRow {
        FrameCostSource source;
        /// The things of the source the lit pass draws, however many meshes and levels each is drawn with
        uint32_t instances = 0;
        FrameCostDraws main;
        FrameCostDraws shadow;
    };

    /**
     * @brief The cost of one frame of a Renderer3D by source: a one-shot request (Renderer3D::RequestFrameCosts()) that the frame fills. No
     * device in it.
     *
     * Counted is what the device is asked for in the lit pass and in the shadow map: a culled instance is not, a cascade that draws one again
     * counts it again, and a copy a level fades away counts, since its vertices are run. A draw that holds instances of several sources counts
     * once in the row of each, so the draw calls of the rows may add up to more than the total of the pass; the triangles do not. The totals
     * also hold what belongs to no row: the sky and the decals. The passes of the ambient occlusion, the screen-space reflections, the motion
     * vectors and what follows the lit picture are not counted.
     *
     * Whoever fills the Scene3D names the sources of what it appends, by index ranges kept here. What it does not name is in the totals alone.
     * Particles need no name: their billboards are one row.
     */
    class FrameCosts final : public RefCounted {
    public:
        /// Forgets the names and the numbers: the Scene3D is about to be filled again
        void Restart();

        /// The source that @p owner names with the kind and the model of @p source, added as @p source when there is none yet. A null
        /// @p owner gathers all of one kind and model in one row
        uint32_t FindOrAddSource(const void* owner, FrameCostSource source);
        /// Instances [first, first + count) of Scene3D::instances are one thing of @p source
        void NameInstances(size_t first, size_t count, uint32_t source);
        /// Instance set @p set of Scene3D::instanceSets draws copies of @p source. The sets of one source hold the same copies in one order
        void NameSet(size_t set, uint32_t source);

        /// Takes which instance of the list each InstanceData of @p batches is, built with @p visibility. Before the CountBatch() calls
        void ReadBatches(const InstanceBatches& batches, Span<const uint8_t> visibility);
        /// One draw of instances [first, first + count) of the built InstanceData, all of the mesh of @p draw
        void CountBatch(FrameCostPass pass, const InstanceBatch& draw, uint32_t first, uint32_t count);
        /// One draw of a group of a set of @p mesh
        void CountSet(FrameCostPass pass, const InstanceSetDraw& draw, const Mesh& mesh);
        /// One draw of @p count billboards, two triangles each
        void CountBillboards(uint32_t count);
        /// One draw of no source
        void CountOther(FrameCostPass pass, uint64_t triangles);
        /// The frame is drawn: the sources that drew nothing are dropped and Rows() can be read
        void Finish();

        /// Whether a frame has filled the report
        [[nodiscard]] bool IsDone() const {
            return _isDone;
        }
        /// In the order the sources were named
        [[nodiscard]] Span<const FrameCostRow> Rows() const {
            return {_rows.data(), _rows.size()};
        }
        [[nodiscard]] const FrameCostDraws& Total(FrameCostPass pass) const {
            return pass == FrameCostPass::Main ? _main : _shadow;
        }

    private:
        /// One thing of a source: a range of NameInstances()
        struct Copy {
            uint32_t source = 0;
            bool isCounted = false;  ///< in the instances of its row
        };

        [[nodiscard]] FrameCostDraws& TotalOf(FrameCostPass pass) {
            return pass == FrameCostPass::Main ? _main : _shadow;
        }
        /// Adds to the row of @p source; the draw call once for the draw that _drawSerial numbers
        void AddToRow(FrameCostPass pass, uint32_t source, uint64_t triangles);

        Vector<FrameCostRow> _rows;
        Vector<const void*> _owners;  // of each row, until Finish()
        Vector<Copy> _copies;
        Vector<uint32_t> _copyOfInstance;  // by list index
        Vector<uint32_t> _sourceOfSet;     // by set index
        Vector<uint32_t> _listIndices;     // by InstanceData index
        Vector<uint64_t> _countedInDraw;   // of each row, the last draw that counted in its drawCalls
        // By (source, first copy of a group): the most copies a set of the source draws of that group
        HashMap<uint64_t, uint32_t> _groupCopies;
        FrameCostDraws _main;
        FrameCostDraws _shadow;
        uint64_t _drawSerial = 0;
        bool _isDone = false;
    };

}  // namespace BECore

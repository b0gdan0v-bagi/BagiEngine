#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/Scene/Streaming/WorldPiece.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// How near a piece must be to be held, in world units
    struct StreamingDistances {
        float loadDistance = 0.0f;  // a piece this near is loaded
        float unloadMargin = 0.0f;  // a held one is dropped only this much further out
        float pathAhead = 0.0f;     // how much of the path before the focus loads pieces, by arc length
        float pathBehind = 0.0f;    // the same behind it
    };

    /// A piece to hold
    struct StreamingWanted {
        size_t piece = 0;            // index in the pieces
        double distance = 0.0;       // to its edge from the focus or the path window; negative inside
        double focusDistance = 0.0;  // the same from the focus alone
        bool held = false;           // false: it is to be loaded
    };

    /// The answer of StreamingPlan::Select, in buffers the caller keeps
    struct StreamingSelection {
        Vector<StreamingWanted> wanted;  // to load and to keep, in the order to load them (`Scene/Streaming/CLAUDE.md`, "Selection")
        Vector<size_t> dropped;          // held and not wanted any more, by index
    };

    /**
     * @brief Which pieces of a world to hold, from a focus and a path: places in, indices out, no engine service (`Scene/Streaming/CLAUDE.md`)
     */
    class StreamingPlan {
    public:
        /**
         * @brief Takes the path as places; fewer than two points are no path
         *
         * A path that starts with the whole of the one before has only grown: where the focus stood along it is kept.
         */
        void SetPath(Span<const Vec3d> path);

        /**
         * @brief Answers for @p focus into @p selection; a call with buffers that have held as many pieces allocates nothing
         *
         * @param isHeld Whether the piece of an index is held now
         */
        void Select(Span<const WorldPiece> pieces, const Vec3d& focus, const StreamingDistances& distances, FunctionRef<bool(size_t)> isHeld, StreamingSelection& selection);

        /**
         * @brief Takes out of the wanted pieces of @p selection those whose assets do not fit into @p budget bytes, nearest first; a held one
         * among them joins `dropped`. Allocates nothing with buffers that have held as much
         *
         * A piece the focus is inside stays whatever it takes. A held piece counts as @p margin nearer, so two at one distance do not swap.
         *
         * @param budget 0 is no limit
         * @param assetBytes What each asset takes, by its number; one that several pieces hold counts once
         * @param assetsOf The numbers of the assets of a piece, none twice; empty for a piece that was never loaded, which therefore fits
         */
        void Admit(StreamingSelection& selection, uint64_t budget, float margin, Span<const uint64_t> assetBytes, FunctionRef<Span<const uint32_t>(size_t piece)> assetsOf);

    private:
        struct PathPoint {
            double distanceSquared = 0.0;
            double arc = 0.0;
        };

        [[nodiscard]] bool HasPath() const {
            return _path.size() >= 2;
        }

        void FollowPath(const Vec3d& focus, const StreamingDistances& distances);

        /// The point of the path between the arc lengths @p from and @p to that is nearest to @p target, the first of equal ones
        [[nodiscard]] PathPoint Nearest(const Vec3d& target, double from, double to) const;

        Vector<Vec3d> _path;
        Vector<double> _arcs;    // arc length of the path at each of its points
        Vec3d _focus;            // of the last Select
        double _arc = 0.0;       // where the focus stood along the path then
        bool _followed = false;  // false: the next Select searches the whole path

        // Of Admit(), kept for their capacity
        Vector<size_t> _order;     // places in `wanted`, in the order the budget is given out
        Vector<uint8_t> _fits;     // by place in `wanted`
        Vector<uint8_t> _counted;  // by asset number
    };

}  // namespace BECore

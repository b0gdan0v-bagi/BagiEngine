#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <cstdint>

/**
 * @file NavSearch3D.h
 * @brief The search of a path over ground that is asked about point by point (`Physics/Jolt/Navigation/CLAUDE.md`); every length is in metres
 */

namespace BECore {

    /// What a search asks about the world
    class INavProbe3D {
    public:
        virtual ~INavProbe3D() = default;

        /// The height of the first surface that the vertical through (@p x, @p z) meets from @p top down to @p bottom; empty for none, for one that
        /// cannot be stood on and for a @p top inside a solid
        [[nodiscard]] virtual Optional<float> FindGround(float x, float z, float top, float bottom) = 0;

        /// True when the walker meets nothing on its way from standing on @p from to standing on @p to
        [[nodiscard]] virtual bool IsClear(const Vec3& from, const Vec3& to) = 0;
    };

    struct NavRequest3D {
        Vec3 from;
        Vec3 to;
        float cell = 0.0f;     // the side of the grid
        float reach = 0.0f;    // how near `to` ends the path, horizontally
        float maxRise = 0.0f;  // up or down, from one point of a move to the next
        float piece = 0.0f;    // the longest way, horizontally, between two points of a move
        float height = 0.0f;   // of the walker: how far above its ground a target still is at it
        float below = 0.0f;    // how far under `from` its ground is looked for
    };

    /// A* over a grid whose nodes are probed as they are reached. It keeps nothing between searches but the storage of its lists
    class NavSearch3D {
    public:
        /// A search that would expand more finds no path
        static constexpr uint32_t kMaxExpandedNodes = 32768;

        /**
         * @brief The points from the ground under `from` to within reach of `to`, into @p out, which is emptied; it stays empty where there is no path
         * @return how near the target the search came, 0 for a path; empty when there is no ground under `from`
         */
        Optional<float> Find(const NavRequest3D& request, INavProbe3D& probe, Vector<Vec3>& out);

    private:
        struct Node {
            Vec3 point;                 // on the ground
            float cost = 0.0f;          // of the way from the start
            int32_t parent = -1;        // -1 for the start
            int32_t nextInColumn = -1;  // the node of another floor of the same cell
            int32_t cellX = 0;          // counted from the cell of the start
            int32_t cellZ = 0;
            bool closed = false;
        };

        struct Open {
            float estimate = 0.0f;   // cost and what is left at least
            float remaining = 0.0f;  // what is left at least
            uint32_t order = 0;      // of the entry, so that equal ones leave in one order everywhere
            int32_t node = 0;
        };

        /// Where the walker stands after walking straight from @p from to (@p x, @p z); empty when the ground does not let it, or, with @p sweep,
        /// something is in the way
        Optional<Vec3> Walk(const NavRequest3D& request, INavProbe3D& probe, const Vec3& from, float x, float z, bool sweep) const;
        void Expand(const NavRequest3D& request, INavProbe3D& probe, int32_t index);
        /// Drops each point that the walker can pass by on a straight line
        void Straighten(const NavRequest3D& request, INavProbe3D& probe, Vector<Vec3>& points) const;
        /// The slot of @p _columns that holds the cell, or the empty one it goes into
        [[nodiscard]] size_t FindColumn(int32_t cellX, int32_t cellZ) const;
        int32_t AddNode(const Node& node);
        void GrowColumns();
        void Push(const NavRequest3D& request, int32_t index);

        Vector<Node> _nodes;
        Vector<int32_t> _columns;  // open addressing by cell: the first node of the column, -1 for an empty slot; its size is a power of two
        size_t _columnCount = 0;
        Vector<Open> _open;  // a heap, the least estimate on top
        uint32_t _order = 0;
    };

}  // namespace BECore

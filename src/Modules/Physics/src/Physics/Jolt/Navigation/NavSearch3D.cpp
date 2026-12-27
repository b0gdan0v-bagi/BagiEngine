#include "NavSearch3D.h"

#include <EASTL/algorithm.h>
#include <EASTL/heap.h>
#include <cfloat>
#include <cmath>

// Only IEEE operations and sqrt, ceil: the module is compiled without contraction, so a search gives the same points everywhere

namespace BECore {

    namespace {

        /// Two heights of one cell nearer than this are one floor: floors that a walker fits between are much farther apart
        constexpr float kSameFloor = 0.25f;
        constexpr size_t kMinColumns = 256;

        struct Step {
            int32_t x = 0;
            int32_t z = 0;
        };

        constexpr Step kSteps[] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};

        float Horizontal(const Vec3& from, const Vec3& to) {
            const float x = to.x - from.x;
            const float z = to.z - from.z;
            return std::sqrt(x * x + z * z);
        }

        /// How far the target is above or below what a walker that stands on @p ground reaches
        float OutOfHeight(const NavRequest3D& request, const Vec3& ground) {
            return eastl::max(eastl::max(ground.y - request.maxRise - request.to.y, request.to.y - ground.y - request.height), 0.0f);
        }

        /// The order of the heap: true when @p left leaves after @p right
        template <typename TOpen>
        bool LeavesLater(const TOpen& left, const TOpen& right) {
            if (left.estimate != right.estimate) {
                return left.estimate > right.estimate;
            }
            return left.remaining != right.remaining ? left.remaining > right.remaining : left.order > right.order;
        }

    }  // namespace

    Optional<float> NavSearch3D::Find(const NavRequest3D& request, INavProbe3D& probe, Vector<Vec3>& out) {
        out.clear();
        _nodes.clear();
        _open.clear();
        _columns.assign(eastl::max(_columns.size(), kMinColumns), -1);
        _columnCount = 0;
        _order = 0;
        const Optional<float> ground = probe.FindGround(request.from.x, request.from.z, request.from.y + request.maxRise, request.from.y - request.below);
        if (!ground) {
            return {};
        }
        Node start;
        start.point = {request.from.x, *ground, request.from.z};
        Push(request, AddNode(start));

        float nearest = FLT_MAX;
        uint32_t expanded = 0;
        while (!_open.empty() && expanded < kMaxExpandedNodes) {
            eastl::pop_heap(_open.begin(), _open.end(), &LeavesLater<Open>);
            const int32_t index = _open.back().node;
            _open.pop_back();
            if (_nodes[index].closed) {
                continue;  // a better way to it left the heap first
            }
            _nodes[index].closed = true;
            ++expanded;

            const Vec3 point = _nodes[index].point;
            const float across = Horizontal(point, request.to);
            const float above = OutOfHeight(request, point);
            nearest = eastl::min(nearest, std::sqrt(across * across + above * above));
            bool found = above == 0.0f && across <= request.reach;
            Optional<Vec3> last;
            // A reach shorter than the grid may hold no node: the target itself is tried from the cells next to it
            if (!found && across <= request.cell) {
                last = Walk(request, probe, point, request.to.x, request.to.z, true);
                found = last && OutOfHeight(request, *last) == 0.0f;
            }
            if (found) {
                if (above != 0.0f || across > request.reach) {
                    out.push_back(*last);
                }
                for (int32_t at = index; at >= 0; at = _nodes[at].parent) {
                    out.push_back(_nodes[at].point);
                }
                eastl::reverse(out.begin(), out.end());
                Straighten(request, probe, out);
                return 0.0f;
            }
            Expand(request, probe, index);
        }
        return nearest;
    }

    Optional<Vec3> NavSearch3D::Walk(const NavRequest3D& request, INavProbe3D& probe, const Vec3& from, float x, float z, bool sweep) const {
        const float alongX = x - from.x;
        const float alongZ = z - from.z;
        const float length = std::sqrt(alongX * alongX + alongZ * alongZ);
        const int32_t pieces = eastl::max(static_cast<int32_t>(std::ceil(length / request.piece)), 1);
        Vec3 at = from;
        for (int32_t i = 1; i <= pieces; ++i) {
            const float part = static_cast<float>(i) / static_cast<float>(pieces);
            const float nextX = i == pieces ? x : from.x + alongX * part;
            const float nextZ = i == pieces ? z : from.z + alongZ * part;
            const Optional<float> ground = probe.FindGround(nextX, nextZ, at.y + request.maxRise, at.y - request.maxRise);
            if (!ground) {
                return {};
            }
            const Vec3 next{nextX, *ground, nextZ};
            if (sweep && !probe.IsClear(at, next)) {
                return {};
            }
            at = next;
        }
        return at;
    }

    void NavSearch3D::Expand(const NavRequest3D& request, INavProbe3D& probe, int32_t index) {
        const Node from = _nodes[index];  // a copy: an added node moves the list
        for (const Step& step : kSteps) {
            const int32_t cellX = from.cellX + step.x;
            const int32_t cellZ = from.cellZ + step.z;
            const float x = request.from.x + static_cast<float>(cellX) * request.cell;
            const float z = request.from.z + static_cast<float>(cellZ) * request.cell;
            const Optional<Vec3> ground = Walk(request, probe, from.point, x, z, false);
            if (!ground) {
                continue;
            }
            int32_t node = _columns[FindColumn(cellX, cellZ)];
            while (node >= 0 && std::abs(_nodes[node].point.y - ground->y) > kSameFloor) {
                node = _nodes[node].nextInColumn;
            }
            const float cost = from.cost + Horizontal(from.point, *ground);
            if (node >= 0 && (_nodes[node].closed || _nodes[node].cost <= cost)) {
                continue;
            }
            // The sweeps cost the most, so only a way that would be taken pays them
            if (!Walk(request, probe, from.point, x, z, true)) {
                continue;
            }
            if (node < 0) {
                Node added;
                added.point = *ground;
                added.cellX = cellX;
                added.cellZ = cellZ;
                node = AddNode(added);
            }
            _nodes[node].cost = cost;
            _nodes[node].parent = index;
            Push(request, node);
        }
    }

    void NavSearch3D::Straighten(const NavRequest3D& request, INavProbe3D& probe, Vector<Vec3>& points) const {
        if (points.size() < 3) {
            return;
        }
        size_t kept = 0;
        for (size_t i = 1; i + 1 < points.size(); ++i) {
            const Vec3& next = points[i + 1];
            const Optional<Vec3> end = Walk(request, probe, points[kept], next.x, next.z, true);
            if (!end || std::abs(end->y - next.y) > kSameFloor) {  // another floor of that place
                points[++kept] = points[i];
            }
        }
        points[++kept] = points.back();
        points.resize(kept + 1);
    }

    size_t NavSearch3D::FindColumn(int32_t cellX, int32_t cellZ) const {
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cellX)) << 32) | static_cast<uint32_t>(cellZ);
        // Fibonacci hashing: the high bits of the product mix both halves
        const size_t mask = _columns.size() - 1;
        size_t slot = static_cast<size_t>((key * 0x9E3779B97F4A7C15ull) >> 32) & mask;
        while (_columns[slot] >= 0 && (_nodes[_columns[slot]].cellX != cellX || _nodes[_columns[slot]].cellZ != cellZ)) {
            slot = (slot + 1) & mask;
        }
        return slot;
    }

    int32_t NavSearch3D::AddNode(const Node& node) {
        if ((_columnCount + 1) * 2 > _columns.size()) {
            GrowColumns();
        }
        const int32_t index = static_cast<int32_t>(_nodes.size());
        _nodes.push_back(node);
        const size_t slot = FindColumn(node.cellX, node.cellZ);
        _nodes[index].nextInColumn = _columns[slot];
        _columnCount += _columns[slot] < 0 ? 1 : 0;
        _columns[slot] = index;
        return index;
    }

    void NavSearch3D::GrowColumns() {
        _columns.assign(_columns.size() * 2, -1);
        // The last node added to a column is its first, as AddNode() leaves it; the chains themselves stand
        for (size_t i = 0; i < _nodes.size(); ++i) {
            _columns[FindColumn(_nodes[i].cellX, _nodes[i].cellZ)] = static_cast<int32_t>(i);
        }
    }

    void NavSearch3D::Push(const NavRequest3D& request, int32_t index) {
        const Node& node = _nodes[index];
        const float remaining = eastl::max(Horizontal(node.point, request.to) - request.reach, 0.0f);
        _open.push_back({node.cost + remaining, remaining, _order++, index});
        eastl::push_heap(_open.begin(), _open.end(), &LeavesLater<Open>);
    }

}  // namespace BECore

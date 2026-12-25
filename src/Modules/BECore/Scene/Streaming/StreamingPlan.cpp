#include "StreamingPlan.h"

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <cmath>

namespace BECore {

    namespace {

        // A focus off the line, on the inside of a bend, moves along the path faster than it moves
        constexpr double kReachPerMove = 2.0;

    }  // namespace

    void StreamingPlan::SetPath(Span<const Vec3d> path) {
        const bool grown = path.size() >= _path.size() && eastl::equal(_path.begin(), _path.end(), path.begin());
        _followed = _followed && grown;

        _path.assign(path.begin(), path.end());
        _arcs.clear();
        _arcs.reserve(_path.size());
        double arc = 0.0;
        for (size_t i = 0; i < _path.size(); ++i) {
            if (i > 0) {
                arc += (_path[i] - _path[i - 1]).Length();
            }
            _arcs.push_back(arc);
        }
    }

    StreamingPlan::PathPoint StreamingPlan::Nearest(const Vec3d& target, double from, double to) const {
        PathPoint nearest{std::numeric_limits<double>::infinity(), from};
        // The first segment that ends at or after `from`
        const auto first = static_cast<size_t>(eastl::lower_bound(_arcs.begin() + 1, _arcs.end(), from) - (_arcs.begin() + 1));
        for (size_t i = first; i + 1 < _path.size() && _arcs[i] <= to; ++i) {
            const Vec3d step = _path[i + 1] - _path[i];
            const double length = _arcs[i + 1] - _arcs[i];
            double along = 0.0;  // of the segment, 0 to 1, kept inside the range
            if (length > 0.0) {
                const double low = std::max(from - _arcs[i], 0.0) / length;
                const double high = std::min(to - _arcs[i], length) / length;
                along = std::clamp(Dot(target - _path[i], step) / (length * length), low, high);
            }
            const double distanceSquared = (target - (_path[i] + step * along)).LengthSquared();
            if (distanceSquared < nearest.distanceSquared) {
                nearest = {distanceSquared, _arcs[i] + along * length};
            }
        }
        return nearest;
    }

    void StreamingPlan::FollowPath(const Vec3d& focus, const StreamingDistances& distances) {
        const double total = _arcs.back();
        const double moved = (focus - _focus).Length();
        // Negated so that a focus that is no number jumps too, and leaves nothing behind
        const bool jumped = !_followed || !(moved <= std::max(distances.loadDistance, distances.pathAhead));
        double from = 0.0;
        double to = total;
        if (!jumped) {
            const double reach = kReachPerMove * moved + distances.unloadMargin;
            from = std::max(_arc - reach, 0.0);
            to = std::min(_arc + reach, total);
        }
        _arc = Nearest(focus, from, to).arc;
        _focus = focus;
        _followed = true;
    }

    void StreamingPlan::Select(Span<const WorldPiece> pieces, const Vec3d& focus, const StreamingDistances& distances, FunctionRef<bool(size_t)> isHeld, StreamingSelection& selection) {
        selection.wanted.clear();
        selection.dropped.clear();
        selection.wanted.reserve(pieces.size());
        selection.dropped.reserve(pieces.size());

        double from = 0.0;
        double to = 0.0;
        if (HasPath()) {
            FollowPath(focus, distances);
            from = std::max(_arc - distances.pathBehind, 0.0);
            to = std::min(_arc + distances.pathAhead, _arcs.back());
        }

        for (size_t i = 0; i < pieces.size(); ++i) {
            const WorldPiece& piece = pieces[i];
            const double toFocus = (piece.place - focus).Length();
            double distance = toFocus;
            if (HasPath()) {
                distance = std::min(distance, std::sqrt(Nearest(piece.place, from, to).distanceSquared));
            }
            distance -= piece.radius;

            const bool held = isHeld(i);
            const double limit = static_cast<double>(distances.loadDistance) + (held ? distances.unloadMargin : 0.0f);
            if (distance <= limit) {
                selection.wanted.push_back({i, distance, toFocus - piece.radius, held});
            } else if (held) {
                selection.dropped.push_back(i);
            }
        }

        // What the focus or the window has reached counts as equally near: along a path the way to the focus says what is wanted first
        eastl::sort(selection.wanted.begin(), selection.wanted.end(), [](const StreamingWanted& left, const StreamingWanted& right) {
            const double leftReach = std::max(left.distance, 0.0);
            const double rightReach = std::max(right.distance, 0.0);
            if (leftReach != rightReach) {
                return leftReach < rightReach;
            }
            return left.focusDistance != right.focusDistance ? left.focusDistance < right.focusDistance : left.piece < right.piece;
        });
    }

    void StreamingPlan::Admit(StreamingSelection& selection, uint64_t budget, float margin, Span<const uint64_t> assetBytes, FunctionRef<Span<const uint32_t>(size_t)> assetsOf) {
        if (budget == 0) {
            return;
        }
        Vector<StreamingWanted>& wanted = selection.wanted;
        _order.clear();
        _order.reserve(wanted.size());
        for (size_t i = 0; i < wanted.size(); ++i) {
            _order.push_back(i);
        }
        eastl::sort(_order.begin(), _order.end(), [&wanted, margin](size_t left, size_t right) {
            const double leftBonus = wanted[left].held ? margin : 0.0f;
            const double rightBonus = wanted[right].held ? margin : 0.0f;
            const double leftReach = std::max(wanted[left].distance - leftBonus, 0.0);
            const double rightReach = std::max(wanted[right].distance - rightBonus, 0.0);
            if (leftReach != rightReach) {
                return leftReach < rightReach;
            }
            const double leftFocus = wanted[left].focusDistance - leftBonus;
            const double rightFocus = wanted[right].focusDistance - rightBonus;
            return leftFocus != rightFocus ? leftFocus < rightFocus : wanted[left].piece < wanted[right].piece;
        });

        _fits.assign(wanted.size(), 0);
        _counted.assign(assetBytes.size(), 0);
        uint64_t total = 0;
        for (const size_t i : _order) {
            const Span<const uint32_t> assets = assetsOf(wanted[i].piece);
            uint64_t more = 0;
            for (const uint32_t asset : assets) {
                more += _counted[asset] != 0 ? 0 : assetBytes[asset];
            }
            if (wanted[i].focusDistance > 0.0 && total + more > budget) {
                continue;
            }
            total += more;
            for (const uint32_t asset : assets) {
                _counted[asset] = 1;
            }
            _fits[i] = 1;
        }

        size_t kept = 0;
        for (size_t i = 0; i < wanted.size(); ++i) {
            if (_fits[i] != 0) {
                wanted[kept++] = wanted[i];
            } else if (wanted[i].held) {
                selection.dropped.push_back(wanted[i].piece);
            }
        }
        wanted.resize(kept);
        eastl::sort(selection.dropped.begin(), selection.dropped.end());
    }

}  // namespace BECore

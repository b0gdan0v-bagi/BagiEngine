#include "BillboardBatches.h"

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <cmath>

namespace BECore {

    void BillboardBatches::Build(Span<const BillboardGroup> groups, const Vec3& eye, const Vec3& forward) {
        BE_PROFILE_SCOPE("BillboardBatches::Build");
        _order.clear();
        for (uint32_t group = 0; group < groups.size(); ++group) {
            const Span<const Billboard> billboards = groups[group].billboards;
            for (uint32_t index = 0; index < billboards.size(); ++index) {
                const float depth = Dot(billboards[index].position - eye, forward);
                // A NaN has no place in an order, and breaks the sort of the others
                if (!std::isnan(depth)) {
                    _order.push_back(Entry{depth, group, index});
                }
            }
        }
        eastl::sort(_order.begin(), _order.end(), [](const Entry& a, const Entry& b) {
            if (a.depth != b.depth) {
                return a.depth > b.depth;
            }
            if (a.group != b.group) {
                return a.group < b.group;
            }
            return a.index < b.index;
        });

        _instances.clear();
        _draws.clear();
        // The capacity of `_order`, which grows in steps: the order of a later frame may cut the same billboards into more draws
        _instances.reserve(_order.capacity());
        _draws.reserve(_order.capacity());
        for (const Entry& entry : _order) {
            const BillboardGroup& group = groups[entry.group];
            const Billboard& billboard = group.billboards[entry.index];
            if (_draws.empty() || _draws.back().texture != group.texture || _draws.back().blend != group.blend || _draws.back().lit != group.lit) {
                _draws.push_back(BillboardDraw{group.texture, group.blend, group.lit, static_cast<uint32_t>(_instances.size()), 0});
            }
            ++_draws.back().instanceCount;
            _instances.push_back(BillboardInstance{Vec4{billboard.position, billboard.rotation}, Vec4{billboard.uvOffset.x, billboard.uvOffset.y, billboard.uvSize.x, billboard.uvSize.y},
                                                   billboard.size, billboard.color});
        }
    }

    uint32_t BillboardBatches::CountFartherThan(float depth) const {
        const auto place = eastl::lower_bound(_order.begin(), _order.end(), depth, [](const Entry& entry, float limit) { return entry.depth > limit; });
        return static_cast<uint32_t>(place - _order.begin());
    }

}  // namespace BECore

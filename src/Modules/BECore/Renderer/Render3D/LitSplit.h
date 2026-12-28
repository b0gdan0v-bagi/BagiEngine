#pragma once

#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The stretches of the lit pass in the order they are drawn: what takes the decals, ahead of the pass that draws them; then the rest; and
    /// apart from it what is see-through, behind the screen-space reflections
    CORE_ENUM(LitPhase, uint8_t, UnderDecals, Main, SeeThrough)

    /// Whether a decal lies on some instance of @p draw, the see-through ones beginning at @p translucentBegin
    [[nodiscard]] inline bool TakesDecals(const InstanceBatch& draw, uint32_t translucentBegin) {
        return !draw.refusesDecals && !OpaquePart(draw, translucentBegin).Empty();
    }

    [[nodiscard]] inline bool TakesDecals(const InstanceSet& set) {
        return set.receiveDecals && InstanceBatches::IsOpaque(set.material);
    }

    /// What each phase of the lit pass draws of the batches and the sets, so that every instance is drawn in exactly one. Needs no device
    struct LitSplit {
        bool decalled = false;          ///< the picture gets decals, so what takes them is drawn under them, in UnderDecals
        bool seeThroughLater = false;   ///< what is see-through is drawn behind the reflections, in SeeThrough
        uint32_t translucentBegin = 0;  ///< InstanceBatches::TranslucentBegin()

        /// The instances of @p draw that @p phase draws
        [[nodiscard]] InstanceRange RangeOf(LitPhase phase, const InstanceBatch& draw) const {
            const InstanceRange opaque = OpaquePart(draw, translucentBegin);
            const InstanceRange seeThrough = SeeThroughPart(draw, translucentBegin);
            const bool underDecals = decalled && !draw.refusesDecals;
            if (phase == LitPhase::UnderDecals) {
                return underDecals ? opaque : InstanceRange{};
            }
            if (phase == LitPhase::SeeThrough) {
                return seeThroughLater ? seeThrough : InstanceRange{};
            }
            return {underDecals ? opaque.end : opaque.first, seeThroughLater ? opaque.end : seeThrough.end};
        }

        /// Whether @p phase draws the groups of @p set
        [[nodiscard]] bool Takes(LitPhase phase, const InstanceSet& set) const {
            const bool underDecals = decalled && TakesDecals(set);
            const bool behindReflections = seeThroughLater && !InstanceBatches::IsOpaque(set.material);
            if (phase == LitPhase::UnderDecals) {
                return underDecals;
            }
            if (phase == LitPhase::SeeThrough) {
                return behindReflections;
            }
            return !underDecals && !behindReflections;
        }
    };

}  // namespace BECore

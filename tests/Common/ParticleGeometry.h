#pragma once

#include <BECore/Particles/ParticleSimulation.h>

namespace BECore::Tests {

    /// The quads of every live particle in one range; returns their number
    inline size_t BuildAllQuads(const ParticleSimulation& simulation, const ParticleEffect& effect, const Rect& source, Vec2 textureSize, Vector<GeometryVertex>& vertices, Vector<int>& indices) {
        const ParticleSimulation::GeometryFrame frame = simulation.PrepareGeometry(effect, source, textureSize, vertices, indices);
        const size_t quads = simulation.GetLiveCount();
        simulation.BuildQuads(frame, 0, quads, vertices.data());
        return quads;
    }

    /// The billboards of every live particle in one range; returns their number
    inline size_t BuildAllBillboards(const ParticleSimulation& simulation, const ParticleEffect& effect, const Rect& source, Vec2 textureSize, Vector<Billboard>& billboards) {
        const ParticleSimulation::GeometryFrame frame = simulation.PrepareBillboards(effect, source, textureSize, billboards);
        simulation.BuildBillboardRange(frame, 0, billboards.size(), billboards.data());
        return billboards.size();
    }

}  // namespace BECore::Tests

#include "FrameCosts.h"

#include <BECore/Renderer/Render3D/Mesh.h>

namespace BECore {

    namespace {

        constexpr uint32_t kUnnamed = std::numeric_limits<uint32_t>::max();
        constexpr uint32_t kIndicesPerTriangle = 3;
        constexpr uint32_t kBillboardTriangles = 2;

    }  // namespace

    void FrameCosts::Restart() {
        _rows.clear();
        _owners.clear();
        _copies.clear();
        _copyOfInstance.clear();
        _sourceOfSet.clear();
        _listIndices.clear();
        _countedInDraw.clear();
        _groupCopies.clear();
        _main = {};
        _shadow = {};
        _drawSerial = 0;
        _isDone = false;
    }

    uint32_t FrameCosts::FindOrAddSource(const void* owner, FrameCostSource source) {
        for (uint32_t i = 0; i < _rows.size(); ++i) {
            if (_owners[i] == owner && _rows[i].source.kind == source.kind && _rows[i].source.model == source.model) {
                return i;
            }
        }
        _rows.push_back(FrameCostRow{.source = std::move(source)});
        _owners.push_back(owner);
        _countedInDraw.push_back(0);
        return static_cast<uint32_t>(_rows.size() - 1);
    }

    void FrameCosts::NameInstances(size_t first, size_t count, uint32_t source) {
        if (count == 0) {
            return;
        }
        if (_copyOfInstance.size() < first + count) {
            _copyOfInstance.resize(first + count, kUnnamed);
        }
        const auto copy = static_cast<uint32_t>(_copies.size());
        _copies.push_back({source});
        for (size_t i = first; i < first + count; ++i) {
            _copyOfInstance[i] = copy;
        }
    }

    void FrameCosts::NameSet(size_t set, uint32_t source) {
        if (_sourceOfSet.size() <= set) {
            _sourceOfSet.resize(set + 1, kUnnamed);
        }
        _sourceOfSet[set] = source;
    }

    void FrameCosts::ReadBatches(const InstanceBatches& batches, Span<const uint8_t> visibility) {
        batches.ListIndices(visibility, _listIndices);
    }

    void FrameCosts::AddToRow(FrameCostPass pass, uint32_t source, uint64_t triangles) {
        FrameCostRow& row = _rows[source];
        FrameCostDraws& draws = pass == FrameCostPass::Main ? row.main : row.shadow;
        draws.triangles += triangles;
        if (_countedInDraw[source] != _drawSerial) {
            _countedInDraw[source] = _drawSerial;
            ++draws.drawCalls;
        }
    }

    void FrameCosts::CountBatch(FrameCostPass pass, const InstanceBatch& draw, uint32_t first, uint32_t count) {
        const uint64_t triangles = draw.mesh->IndexCount() / kIndicesPerTriangle;
        CountOther(pass, triangles * count);
        for (uint32_t i = first; i < first + count; ++i) {
            const uint32_t index = _listIndices[i];
            if (index >= _copyOfInstance.size() || _copyOfInstance[index] == kUnnamed) {
                continue;
            }
            Copy& copy = _copies[_copyOfInstance[index]];
            AddToRow(pass, copy.source, triangles);
            if (pass == FrameCostPass::Main && !copy.isCounted) {
                copy.isCounted = true;
                ++_rows[copy.source].instances;
            }
        }
    }

    void FrameCosts::CountSet(FrameCostPass pass, const InstanceSetDraw& draw, const Mesh& mesh) {
        const uint64_t triangles = uint64_t{mesh.IndexCount() / kIndicesPerTriangle} * draw.instanceCount;
        CountOther(pass, triangles);
        if (draw.set >= _sourceOfSet.size() || _sourceOfSet[draw.set] == kUnnamed) {
            return;
        }
        const uint32_t source = _sourceOfSet[draw.set];
        AddToRow(pass, source, triangles);
        if (pass != FrameCostPass::Main) {
            return;
        }
        // The levels and primitives of a model draw the same copies, so a group counts once, by the set that draws the most of it
        uint32_t& counted = _groupCopies[(uint64_t{source} << std::numeric_limits<uint32_t>::digits) | draw.firstInstance];
        if (draw.instanceCount > counted) {
            _rows[source].instances += draw.instanceCount - counted;
            counted = draw.instanceCount;
        }
    }

    void FrameCosts::CountBillboards(uint32_t count) {
        const uint32_t source = FindOrAddSource(nullptr, FrameCostSource{.kind = FrameCostKind::Particles, .name = String("particles")});
        const uint64_t triangles = uint64_t{kBillboardTriangles} * count;
        CountOther(FrameCostPass::Main, triangles);
        AddToRow(FrameCostPass::Main, source, triangles);
        _rows[source].instances += count;
    }

    void FrameCosts::CountOther(FrameCostPass pass, uint64_t triangles) {
        ++_drawSerial;
        FrameCostDraws& total = TotalOf(pass);
        total.triangles += triangles;
        ++total.drawCalls;
    }

    void FrameCosts::Finish() {
        _rows.erase(std::remove_if(_rows.begin(), _rows.end(), [](const FrameCostRow& row) { return row.main.drawCalls == 0 && row.shadow.drawCalls == 0; }), _rows.end());
        _owners.clear();
        _isDone = true;
    }

}  // namespace BECore

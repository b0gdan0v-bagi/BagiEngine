#include "TerrainChunkBuild.h"

#include <BECore/Memory/MemTag.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    IntrusivePtr<TerrainChunkBuild> TerrainChunkBuild::StartChunks(IntrusivePtr<const TerrainHeights> heights, const TerrainChunkGrid& grid, Vector<TerrainChunkLevel> chunks) {
        IntrusivePtr<TerrainChunkBuild> build = New<TerrainChunkBuild>(PassKey<TerrainChunkBuild>{});
        build->_heights = std::move(heights);
        build->_grid = grid;
        build->_meshes.resize(chunks.size());
        build->_chunks = std::move(chunks);
        build->_isCutTaken = true;
        build->_isCut.store(true, std::memory_order_relaxed);
        return Run(std::move(build));
    }

    IntrusivePtr<TerrainChunkBuild> TerrainChunkBuild::StartTile(IntrusivePtr<const TerrainHeights> heights, uint32_t chunkCells, const Optional<TerrainView>& view) {
        IntrusivePtr<TerrainChunkBuild> build = New<TerrainChunkBuild>(PassKey<TerrainChunkBuild>{});
        build->_heights = std::move(heights);
        build->_isWholeTile = true;
        build->_chunkCells = chunkCells;
        build->_view = view;
        return Run(std::move(build));
    }

    IntrusivePtr<TerrainChunkBuild> TerrainChunkBuild::StartGround(TerrainSource source, uint32_t chunkCells, const Optional<TerrainView>& view) {
        IntrusivePtr<TerrainChunkBuild> build = New<TerrainChunkBuild>(PassKey<TerrainChunkBuild>{});
        build->_source = std::move(source);
        build->_isWholeTile = true;
        build->_chunkCells = chunkCells;
        build->_view = view;
        return Run(std::move(build));
    }

    IntrusivePtr<TerrainChunkBuild> TerrainChunkBuild::Run(IntrusivePtr<TerrainChunkBuild> build) {
        TaskManager::GetInstance().Run(BuildInBackground(build), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Build terrain chunks"));
        return build;
    }

    Optional<TerrainCut> TerrainChunkBuild::TakeCut() {
        if (_isCutTaken || !_isCut.load(std::memory_order_acquire)) {
            return {};
        }
        _isCutTaken = true;
        return std::move(_cut);
    }

    TerrainGround TerrainChunkBuild::TakeGround() {
        ASSERT(_isCutTaken);
        // The build goes on reading the heights
        return {std::move(_samples), _side, _heights};
    }

    const TerrainChunkLevel* TerrainChunkBuild::FindMade() const {
        return _droppedCount < _madeCount.load(std::memory_order_acquire) ? &_chunks[_droppedCount] : nullptr;
    }

    const MeshData& TerrainChunkBuild::GetMesh() const {
        ASSERT(FindMade() != nullptr);
        return _meshes[_droppedCount];
    }

    void TerrainChunkBuild::DropMesh() {
        ASSERT(FindMade() != nullptr);
        _meshes[_droppedCount++] = {};
    }

    bool TerrainChunkBuild::IsOver() const {
        return _isCut.load(std::memory_order_acquire) && _droppedCount == _chunks.size();
    }

    bool TerrainChunkBuild::IsAbandoned() const {
        return GetRefCount() == 1;
    }

    void TerrainChunkBuild::MakeGround() {
        BE_MEM_TAG(Resource);
        const std::expected<HeightField, String> field = HeightField::FromR16({_source->heightMap.data(), _source->heightMap.size()}, _source->size, _source->minHeight, _source->maxHeight);
        if (field) {
            _samples.assign(field->Samples().begin(), field->Samples().end());
            _side = field->Side();
            _heights = New<TerrainHeights>(CarveTerrainStrips(*field, {_source->strips.data(), _source->strips.size()}));
        }
        _source.reset();
    }

    void TerrainChunkBuild::CutTile() {
        BE_MEM_TAG(Resource);
        if (_heights) {
            _cut = CutTerrain(_heights->GetField(), _chunkCells);
            _grid = _cut.grid;
            if (_view) {
                _chunks = SelectTerrainChunks(_cut, *_view);
                _meshes.resize(_chunks.size());
            }
        }
        _isCut.store(true, std::memory_order_release);
    }

    void TerrainChunkBuild::MakeNext() {
        BE_MEM_TAG(Resource);
        const size_t next = _madeCount.load(std::memory_order_relaxed);
        _meshes[next] = MakeTerrainChunk(_heights->GetField(), _grid, _chunks[next]);
        _madeCount.store(next + 1, std::memory_order_release);
    }

    Task<void> TerrainChunkBuild::BuildInBackground(IntrusivePtr<TerrainChunkBuild> build) {
        // A single-thread build runs a task's first slice inside Run(): yielding puts the work under the frame budget
        co_await Yield();
        if (build->IsAbandoned()) {
            co_return;
        }
        if (build->_source) {
            build->MakeGround();
            co_await YieldIfNeeded();
        }
        if (build->_isWholeTile) {
            build->CutTile();
        }
        for (size_t i = 0; i < build->_chunks.size(); ++i) {
            co_await YieldIfNeeded();
            if (build->IsAbandoned()) {
                co_return;
            }
            build->MakeNext();
        }
    }

}  // namespace BECore

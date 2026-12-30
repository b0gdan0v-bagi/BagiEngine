#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonSprites.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A stretch of the builder's buffers that one `DrawGeometry` call draws: one texture and one blend mode
    struct SkeletonBatchRun {
        ITexture* texture = nullptr;
        BlendMode blend = BlendMode::Alpha;
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
    };

    /**
     * @brief The pose of one skeleton as vertices, indices and runs of equal texture and blend mode, ready for `IRenderer::DrawGeometry`.
     *
     * Made over a validated `SkeletonData` and the `SkeletonSpriteSet` of it (both outlive the builder; one set serves the builders of every
     * instance). `Build` walks the slots in the pose's draw order, first is behind. The buffers are sized at construction to the worst case of the
     * data, so `Build` never allocates (`Skeleton2D/CLAUDE.md`, "Drawing").
     */
    class SkeletonBatchBuilder {
    public:
        SkeletonBatchBuilder(const SkeletonData& data, const SkeletonSpriteSet& sprites);

        /**
         * @brief The skins the attachments are looked up in, in the order of `ResolveAttachment`; the default is skin 0 alone.
         *
         * Copied into storage sized to the skin count, so a longer list is cut to it. Costs one lookup per slot in the next `Build`.
         */
        void SetSkins(Span<const uint32_t> skins);

        /**
         * @brief Fills `Vertices()`, `Indices()` and `Runs()` from @p pose, which has had `ComputeWorld()`.
         *
         * @param placement skeleton space to scene space (+Y down on both, so nothing is flipped); the positions are in scene units
         * @details A slot whose attachment is empty, unknown to the skins or without a resolved sprite is skipped and does not break a run.
         * An attachment with a vertex that is not finite after @p placement is skipped whole.
         */
        void Build(const SkeletonPose& pose, const Affine2D& placement);

        /**
         * @brief One `DrawGeometry` per run of the last `Build`, each under the blend mode of its run; the renderer's mode is the same after.
         *
         * `const`, so a later stage may `Build` in an update and `Draw` in `OnDraw()`. Draws nothing when no run was built.
         */
        void Draw(IRenderer& renderer) const;

        /// Valid until the next `Build`
        [[nodiscard]] Span<const GeometryVertex> Vertices() const {
            return {_vertices.data(), _vertices.size()};
        }

        /// Counted from the first vertex of the run they belong to, which is what `DrawGeometry` takes
        [[nodiscard]] Span<const int> Indices() const {
            return {_indices.data(), _indices.size()};
        }

        /// The texture pointers of the runs are valid only until the next `SkeletonSpriteSet::Bind` or `Release` of the set, so a kept build may
        /// be drawn again only while the set's `GetBindCount()` has not moved
        [[nodiscard]] Span<const SkeletonBatchRun> Runs() const {
            return {_runs.data(), _runs.size()};
        }

    private:
        /// What one slot showed last time: the answer of the skin scan and of the sprite lookup, kept while its inputs are the same
        struct SlotCache {
            PoolString name;
            const SkeletonAttachment* attachment = nullptr;
            uint32_t sprite = kNoSprite;
            uint32_t skinsVersion = 0;  ///< 0 is older than every version of the builder, so a new cache always misses
            uint32_t bindCount = 0;
        };

        const SlotCache& Refresh(uint32_t slot, PoolString name);
        void Append(uint32_t slot, const SlotCache& cache, const SkeletonPose& pose, const Affine2D& placement);

        const SkeletonData* _data;
        const SkeletonSpriteSet* _sprites;
        Vector<uint32_t> _skins;
        uint32_t _skinsVersion = 1;
        Vector<SlotCache> _slotCache;
        Vector<Vec2> _scratch;
        Vector<GeometryVertex> _vertices;
        Vector<int> _indices;
        Vector<SkeletonBatchRun> _runs;
    };

}  // namespace BECore

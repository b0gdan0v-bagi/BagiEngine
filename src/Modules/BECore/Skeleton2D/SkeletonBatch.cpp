#include "SkeletonBatch.h"

#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kDefaultSkin = 0;
        constexpr unsigned kMaxChannel = 255;

        /// Two triangles over the corners in the order of `ComputeAttachmentVertices`
        constexpr Array<int, 6> kRegionIndices = {0, 1, 2, 0, 2, 3};

        /// @p a times @p b as a fraction of 255, rounded: 255 x 255 is 255, 255 x 128 is 128, 200 x 128 is 100
        unsigned char MultiplyChannel(unsigned char a, unsigned char b) {
            return static_cast<unsigned char>((static_cast<unsigned>(a) * b + kMaxChannel / 2) / kMaxChannel);
        }

        /// Straight alpha: the colours multiply and nothing else touches them (opacity is the renderer's)
        Color MultiplyColors(Color slot, Color attachment) {
            return Color{MultiplyChannel(slot.r, attachment.r), MultiplyChannel(slot.g, attachment.g), MultiplyChannel(slot.b, attachment.b), MultiplyChannel(slot.a, attachment.a)};
        }

        uint32_t GetAttachmentIndexCount(const SkeletonAttachment& attachment) {
            return attachment.kind == SkeletonAttachmentKind::Region ? static_cast<uint32_t>(kRegionIndices.size()) : static_cast<uint32_t>(attachment.triangles.size());
        }

        bool IsFinite(Vec2 point) {
            return std::isfinite(point.x) && std::isfinite(point.y);
        }

        Vec2 GetUv(const SkeletonAttachment& attachment, uint32_t vertex) {
            if (attachment.kind == SkeletonAttachmentKind::Region) {
                return kRegionUvs[vertex];
            }
            return Vec2{attachment.uvs[vertex * 2], attachment.uvs[vertex * 2 + 1]};
        }

    }  // namespace

    SkeletonBatchBuilder::SkeletonBatchBuilder(const SkeletonData& data, const SkeletonSpriteSet& sprites) : _data(&data), _sprites(&sprites) {
        _skins.reserve(data.skins.size());
        _skins.push_back(kDefaultSkin);
        _slotCache.resize(data.slots.size());

        // The largest attachment each slot can show in any skin, summed: what a frame can write at most
        Vector<uint32_t> slotVertices(data.slots.size(), 0);
        Vector<uint32_t> slotIndices(data.slots.size(), 0);
        for (const SkeletonSkin& skin : data.skins) {
            for (const SkeletonSkinEntry& entry : skin.entries) {
                const size_t slot = static_cast<size_t>(entry.slot);
                const uint32_t vertexCount = GetAttachmentVertexCount(entry.attachment);
                slotVertices[slot] = std::max(slotVertices[slot], vertexCount);
                slotIndices[slot] = std::max(slotIndices[slot], GetAttachmentIndexCount(entry.attachment));
                _scratch.resize(std::max<size_t>(_scratch.size(), vertexCount));
            }
        }
        size_t vertexTotal = 0;
        size_t indexTotal = 0;
        for (size_t slot = 0; slot < data.slots.size(); ++slot) {
            vertexTotal += slotVertices[slot];
            indexTotal += slotIndices[slot];
        }
        _vertices.reserve(vertexTotal);
        _indices.reserve(indexTotal);
        _runs.reserve(data.slots.size());
    }

    void SkeletonBatchBuilder::SetSkins(Span<const uint32_t> skins) {
        _skins.clear();
        for (const uint32_t skin : skins) {
            if (_skins.size() == _skins.capacity()) {
                break;
            }
            _skins.push_back(skin);
        }
        ++_skinsVersion;
    }

    const SkeletonBatchBuilder::SlotCache& SkeletonBatchBuilder::Refresh(uint32_t slot, PoolString name) {
        SlotCache& cache = _slotCache[slot];
        if (cache.skinsVersion == _skinsVersion && cache.bindCount == _sprites->GetBindCount() && cache.name == name) {
            return cache;
        }
        cache.name = name;
        cache.skinsVersion = _skinsVersion;
        cache.bindCount = _sprites->GetBindCount();
        cache.attachment = ResolveAttachment(*_data, Span<const uint32_t>(_skins.data(), _skins.size()), slot, name);
        cache.sprite = cache.attachment ? _sprites->FindSprite(cache.attachment->sprite) : kNoSprite;
        return cache;
    }

    void SkeletonBatchBuilder::Build(const SkeletonPose& pose, const Affine2D& placement) {
        _vertices.clear();
        _indices.clear();
        _runs.clear();

        const Span<const PoolString> names = pose.SlotAttachments();
        for (const uint32_t slot : pose.DrawOrder()) {
            const SlotCache& cache = Refresh(slot, names[slot]);
            if (cache.attachment && cache.sprite != kNoSprite) {
                Append(slot, cache, pose, placement);
            }
        }
    }

    void SkeletonBatchBuilder::Draw(IRenderer& renderer) const {
        for (const SkeletonBatchRun& run : _runs) {
            const ScopedBlendMode blend(renderer, run.blend);
            renderer.DrawGeometry(run.texture, Span<const GeometryVertex>(_vertices.data() + run.firstVertex, run.vertexCount), Span<const int>(_indices.data() + run.firstIndex, run.indexCount), 0.0f,
                                  0.0f);
        }
    }

    void SkeletonBatchBuilder::Append(uint32_t slot, const SlotCache& cache, const SkeletonPose& pose, const Affine2D& placement) {
        const SkeletonAttachment& attachment = *cache.attachment;
        const uint32_t vertexCount = GetAttachmentVertexCount(attachment);
        const Span<Vec2> points(_scratch.data(), vertexCount);
        if (!ComputeAttachmentVertices(*_data, pose, slot, attachment, points)) {
            return;
        }
        for (Vec2& point : points) {
            point = placement.TransformPoint(point);
            if (!IsFinite(point)) {
                return;
            }
        }

        const SkeletonSprite& sprite = _sprites->GetSprite(cache.sprite);
        ITexture* texture = sprite.texture.Get();
        const BlendMode blend = _data->slots[slot].blend;
        if (_runs.empty() || _runs.back().texture != texture || _runs.back().blend != blend) {
            SkeletonBatchRun run;
            run.texture = texture;
            run.blend = blend;
            run.firstVertex = static_cast<uint32_t>(_vertices.size());
            run.firstIndex = static_cast<uint32_t>(_indices.size());
            _runs.push_back(run);
        }
        SkeletonBatchRun& run = _runs.back();

        const Color color = MultiplyColors(pose.SlotColors()[slot], attachment.color);
        const Vec2 uvSize = sprite.uvMax - sprite.uvMin;
        for (uint32_t vertex = 0; vertex < vertexCount; ++vertex) {
            const Vec2 uv = GetUv(attachment, vertex);
            _vertices.push_back(GeometryVertex{points[vertex].x, points[vertex].y, color, sprite.uvMin.x + uv.x * uvSize.x, sprite.uvMin.y + uv.y * uvSize.y});
        }

        // The span of a run starts at its first vertex, so an index is counted from there
        const int base = static_cast<int>(run.vertexCount);
        if (attachment.kind == SkeletonAttachmentKind::Region) {
            for (const int index : kRegionIndices) {
                _indices.push_back(base + index);
            }
        } else {
            for (const int32_t index : attachment.triangles) {
                _indices.push_back(base + index);
            }
        }
        run.vertexCount += vertexCount;
        run.indexCount = static_cast<uint32_t>(_indices.size()) - run.firstIndex;
    }

}  // namespace BECore

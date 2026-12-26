#include "SkeletonResource.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Generated/SkeletonResource.gen.hpp>

namespace BECore {

    namespace {

        template <typename TContainer>
        uint64_t HeapBytes(const TContainer& values) {
            return values.capacity() * sizeof(typename TContainer::value_type);
        }

        uint64_t HeapBytesOf(const SkeletonAttachment& attachment) {
            return HeapBytes(attachment.uvs) + HeapBytes(attachment.triangles) + HeapBytes(attachment.positions) + HeapBytes(attachment.influenceCounts) + HeapBytes(attachment.influences);
        }

        uint64_t HeapBytesOf(const SkeletonClip& clip) {
            uint64_t bytes = HeapBytes(clip.boneTimelines) + HeapBytes(clip.slotTimelines) + HeapBytes(clip.drawOrder) + HeapBytes(clip.events);
            for (const SkeletonBoneTimeline& timeline : clip.boneTimelines) {
                bytes += HeapBytes(timeline.rotate) + HeapBytes(timeline.translate) + HeapBytes(timeline.scale) + HeapBytes(timeline.shear);
            }
            for (const SkeletonSlotTimeline& timeline : clip.slotTimelines) {
                bytes += HeapBytes(timeline.color) + HeapBytes(timeline.attachment);
            }
            for (const SkeletonDrawOrderKey& key : clip.drawOrder) {
                bytes += HeapBytes(key.order);
            }
            for (const SkeletonClipEvent& event : clip.events) {
                bytes += HeapBytes(event.stringValue);
            }
            return bytes;
        }

        uint64_t HeapBytesOf(const SkeletonData& data) {
            uint64_t bytes = HeapBytes(data.bones) + HeapBytes(data.slots) + HeapBytes(data.skins) + HeapBytes(data.clips);
            for (const SkeletonSkin& skin : data.skins) {
                bytes += HeapBytes(skin.entries);
                for (const SkeletonSkinEntry& entry : skin.entries) {
                    bytes += HeapBytesOf(entry.attachment);
                }
            }
            for (const SkeletonClip& clip : data.clips) {
                bytes += HeapBytesOf(clip);
            }
            return bytes;
        }

    }  // namespace

    IntrusivePtr<SkeletonResource> SkeletonResource::Create(PoolString path, SkeletonData data) {
        auto skeleton = New<SkeletonResource>();
        skeleton->_path = path;
        skeleton->_data = std::move(data);
        skeleton->_state = ResourceState::Loaded;
        return skeleton;
    }

    IntrusivePtr<SkeletonResource> SkeletonResource::CreateFailed(PoolString path) {
        auto skeleton = New<SkeletonResource>();
        skeleton->_path = path;
        skeleton->_state = ResourceState::Failed;
        return skeleton;
    }

    ResourceState SkeletonResource::GetState() const {
        return _state;
    }

    PoolString SkeletonResource::GetPath() const {
        return _path;
    }

    uint64_t SkeletonResource::GetMemoryUsage() const {
        return sizeof(SkeletonResource) + HeapBytesOf(_data);
    }

    PoolString SkeletonResource::GetTypeName() const {
        return "SkeletonResource"_intern;
    }

    void SkeletonResource::CollectAssets(Vector<PoolString>& assets) const {
        const TextureLibrary& library = CoreManager::GetTextureLibrary();
        for (const SkeletonSkin& skin : _data.skins) {
            for (const SkeletonSkinEntry& entry : skin.entries) {
                assets.push_back(library.FindTexturePath(entry.attachment.sprite, {}));
            }
        }
    }

}  // namespace BECore

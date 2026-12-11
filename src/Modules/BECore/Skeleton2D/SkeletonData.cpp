#include "SkeletonData.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <Generated/SkeletonData.gen.hpp>

namespace BECore {

    namespace {

        template <typename TItem>
        Optional<uint32_t> FindByName(const Vector<TItem>& items, PoolString name) {
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].name == name) {
                    return static_cast<uint32_t>(i);
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Optional<uint32_t> SkeletonData::FindBone(PoolString boneName) const {
        return FindByName(bones, boneName);
    }

    Optional<uint32_t> SkeletonData::FindSlot(PoolString slotName) const {
        return FindByName(slots, slotName);
    }

    Optional<uint32_t> SkeletonData::FindSkin(PoolString skinName) const {
        return FindByName(skins, skinName);
    }

    Optional<uint32_t> SkeletonData::FindClip(PoolString clipName) const {
        return FindByName(clips, clipName);
    }

}  // namespace BECore

#include "SkeletonValidate.h"

#include <BECore/UI/UITidyMessage.h>
#include <EASTL/sort.h>
#include <cmath>

namespace BECore {

    namespace {

        using Check = std::expected<void, String>;

        /// A bezier's time axis is normalised to its segment, so its controls stay in 0..1 and the curve is a function of time
        constexpr float kBezierMaxControlX = 1.0f;

        /// The sentence for a fault; the caller adds where it was found
        Check Fault(String text) {
            return std::unexpected(std::move(text));
        }

        /// @p inner (a fault without a place) behind @p place, or success as it is
        Check Within(const Check& inner, const String& place) {
            if (inner) {
                return {};
            }
            return Fault(Format("{}: {}", place, inner.error()));
        }

        String Quote(PoolString name) {
            return UIText::Excerpt(name.ToStringView());
        }

        template <typename TEnum>
        bool IsKnownEnum(TEnum value) {
            return !EnumUtils<TEnum>::ToString(value).empty();
        }

        /// A name that is there and is short: @p what is `bone`, `slot`, ...
        Check CheckName(PoolString name, StringView what) {
            if (name.Empty()) {
                return Fault(Format("the {} has no name", what));
            }
            if (name.Length() > SkeletonLimits::kMaxNameBytes) {
                return Fault(Format("the {} has a name of {} bytes, the limit is {}", what, name.Length(), SkeletonLimits::kMaxNameBytes));
            }
            return {};
        }

        Check CheckCount(size_t count, size_t limit, StringView what) {
            if (count > limit) {
                return Fault(Format("{} {}s, the limit is {}", count, what, limit));
            }
            return {};
        }

        /// Quadratic, on lists the limits keep short
        template <typename TItem>
        Check CheckUniqueNames(const Vector<TItem>& items, StringView what) {
            for (size_t i = 0; i < items.size(); ++i) {
                for (size_t j = i + 1; j < items.size(); ++j) {
                    if (items[i].name == items[j].name) {
                        return Fault(Format("the {} '{}' is there twice (numbers {} and {})", what, Quote(items[i].name), i, j));
                    }
                }
            }
            return {};
        }

        bool IsIndex(int32_t value, size_t count) {
            return value >= 0 && static_cast<size_t>(value) < count;
        }

        // ---- bones, slots

        Check CheckBone(const SkeletonBone& bone, size_t index) {
            if (Check named = CheckName(bone.name, "bone"); !named) {
                return named;
            }
            if (bone.parent < -1 || (bone.parent >= 0 && static_cast<size_t>(bone.parent) >= index)) {
                return Fault(Format("the parent {} does not come before the bone", bone.parent));
            }
            const float values[] = {bone.length, bone.x, bone.y, bone.rotation, bone.scaleX, bone.scaleY, bone.shearX, bone.shearY};
            for (const float value : values) {
                if (!std::isfinite(value)) {
                    return Fault("a value is not a finite number");
                }
            }
            if (!IsKnownEnum(bone.inherit)) {
                return Fault("the inherit mode is not one of the known ones");
            }
            return {};
        }

        Check CheckBones(const SkeletonData& data) {
            for (size_t i = 0; i < data.bones.size(); ++i) {
                if (Check bone = CheckBone(data.bones[i], i); !bone) {
                    return Within(bone, Format("bone {} '{}'", i, Quote(data.bones[i].name)));
                }
            }
            return CheckUniqueNames(data.bones, "bone");
        }

        Check CheckSlot(const SkeletonSlot& slot, size_t boneCount) {
            if (Check named = CheckName(slot.name, "slot"); !named) {
                return named;
            }
            if (!IsIndex(slot.bone, boneCount)) {
                return Fault(Format("the bone {} does not exist", slot.bone));
            }
            if (slot.attachment.Length() > SkeletonLimits::kMaxNameBytes) {
                return Fault(Format("the setup attachment has a name of {} bytes, the limit is {}", slot.attachment.Length(), SkeletonLimits::kMaxNameBytes));
            }
            if (!IsKnownEnum(slot.blend)) {
                return Fault("the blend mode is not one of the known ones");
            }
            return {};
        }

        Check CheckSlots(const SkeletonData& data) {
            for (size_t i = 0; i < data.slots.size(); ++i) {
                if (Check slot = CheckSlot(data.slots[i], data.bones.size()); !slot) {
                    return Within(slot, Format("slot {} '{}'", i, Quote(data.slots[i].name)));
                }
            }
            return CheckUniqueNames(data.slots, "slot");
        }

        // ---- attachments

        Check CheckInfluences(const SkeletonAttachment& attachment, size_t vertexCount, size_t boneCount) {
            if (attachment.influenceCounts.size() != vertexCount) {
                return Fault(Format("{} influence counts for {} vertices", attachment.influenceCounts.size(), vertexCount));
            }
            size_t next = 0;
            for (size_t vertex = 0; vertex < vertexCount; ++vertex) {
                const int32_t count = attachment.influenceCounts[vertex];
                if (count < 1 || static_cast<uint32_t>(count) > SkeletonLimits::kMaxInfluences) {
                    return Fault(Format("vertex {} has {} influences, it needs 1 to {}", vertex, count, SkeletonLimits::kMaxInfluences));
                }
                if (attachment.influences.size() - next < static_cast<size_t>(count)) {
                    return Fault(Format("the influence counts add up to more than the {} influences", attachment.influences.size()));
                }
                float weightSum = 0.0f;
                for (int32_t k = 0; k < count; ++k) {
                    const SkeletonInfluence& influence = attachment.influences[next + static_cast<size_t>(k)];
                    if (!IsIndex(influence.bone, boneCount)) {
                        return Fault(Format("vertex {} has the bone {}, which does not exist", vertex, influence.bone));
                    }
                    if (!std::isfinite(influence.x) || !std::isfinite(influence.y) || !std::isfinite(influence.weight)) {
                        return Fault(Format("vertex {} has a value that is not a finite number", vertex));
                    }
                    weightSum += influence.weight;
                }
                if (std::abs(weightSum - 1.0f) > SkeletonLimits::kWeightSumTolerance) {
                    return Fault(Format("the weights of vertex {} add up to {}, not 1", vertex, weightSum));
                }
                next += static_cast<size_t>(count);
            }
            if (next != attachment.influences.size()) {
                return Fault(Format("the influence counts add up to {}, not to the {} influences", next, attachment.influences.size()));
            }
            return {};
        }

        Check CheckMesh(const SkeletonAttachment& attachment, size_t boneCount) {
            const size_t uvCount = attachment.uvs.size();
            if (uvCount == 0 || uvCount % 2 != 0) {
                return Fault(Format("a mesh needs uvs in pairs, it has {} numbers", uvCount));
            }
            const size_t vertexCount = uvCount / 2;
            if (vertexCount > SkeletonLimits::kMaxMeshVertices) {
                return Fault(Format("a mesh of {} vertices, the limit is {}", vertexCount, SkeletonLimits::kMaxMeshVertices));
            }
            for (const float uv : attachment.uvs) {
                if (!std::isfinite(uv)) {
                    return Fault("a uv is not a finite number");
                }
            }
            if (attachment.triangles.empty() || attachment.triangles.size() % 3 != 0) {
                return Fault(Format("{} triangle indices are not a list of triangles", attachment.triangles.size()));
            }
            for (const int32_t index : attachment.triangles) {
                if (!IsIndex(index, vertexCount)) {
                    return Fault(Format("a triangle names the vertex {}, the mesh has {}", index, vertexCount));
                }
            }
            if (attachment.influenceCounts.empty()) {
                if (attachment.positions.size() != uvCount) {
                    return Fault(Format("{} position numbers for {} uv numbers", attachment.positions.size(), uvCount));
                }
                if (!attachment.influences.empty()) {
                    return Fault("a mesh with no influence counts has influences");
                }
                for (const float position : attachment.positions) {
                    if (!std::isfinite(position)) {
                        return Fault("a position is not a finite number");
                    }
                }
                return {};
            }
            if (!attachment.positions.empty()) {
                return Fault("a weighted mesh has positions");
            }
            return CheckInfluences(attachment, vertexCount, boneCount);
        }

        Check CheckRegion(const SkeletonAttachment& attachment) {
            if (!attachment.uvs.empty() || !attachment.triangles.empty() || !attachment.positions.empty() || !attachment.influenceCounts.empty() || !attachment.influences.empty()) {
                return Fault("a region has mesh data");
            }
            return {};
        }

        Check CheckAttachment(const SkeletonAttachment& attachment, size_t boneCount) {
            if (!IsKnownEnum(attachment.kind)) {
                return Fault("the kind is not one of the known ones");
            }
            // The box fields are the region's, but a mesh carries them too and a later reader may not care which
            const float box[] = {attachment.x, attachment.y, attachment.rotation, attachment.scaleX, attachment.scaleY, attachment.width, attachment.height};
            for (const float value : box) {
                if (!std::isfinite(value)) {
                    return Fault("a value is not a finite number");
                }
            }
            return attachment.kind == SkeletonAttachmentKind::Mesh ? CheckMesh(attachment, boneCount) : CheckRegion(attachment);
        }

        // ---- skins

        Check CheckSkinEntries(const SkeletonSkin& skin, size_t slotCount, size_t boneCount) {
            for (size_t i = 0; i < skin.entries.size(); ++i) {
                const SkeletonSkinEntry& entry = skin.entries[i];
                if (!IsIndex(entry.slot, slotCount)) {
                    return Fault(Format("entry {} names the slot {}, which does not exist", i, entry.slot));
                }
                if (Check named = CheckName(entry.attachment.name, "attachment"); !named) {
                    return Within(named, Format("entry {}", i));
                }
                if (Check attachment = CheckAttachment(entry.attachment, boneCount); !attachment) {
                    return Within(attachment, Format("entry {} '{}'", i, Quote(entry.attachment.name)));
                }
            }
            return {};
        }

        /// One attachment name once per slot; a skin has no limit on its entries, so this sorts instead of comparing every pair
        Check CheckUniqueAttachments(const SkeletonSkin& skin) {
            struct Key {
                int32_t slot;
                uint64_t hash;
                size_t entry;
            };
            Vector<Key> keys;
            keys.reserve(skin.entries.size());
            for (size_t i = 0; i < skin.entries.size(); ++i) {
                keys.push_back({skin.entries[i].slot, skin.entries[i].attachment.name.HashValue(), i});
            }
            eastl::sort(keys.begin(), keys.end(), [](const Key& left, const Key& right) {
                if (left.slot != right.slot) {
                    return left.slot < right.slot;
                }
                if (left.hash != right.hash) {
                    return left.hash < right.hash;
                }
                return left.entry < right.entry;
            });
            for (size_t i = 0; i < keys.size(); ++i) {
                for (size_t j = i + 1; j < keys.size() && keys[j].slot == keys[i].slot && keys[j].hash == keys[i].hash; ++j) {
                    if (skin.entries[keys[i].entry].attachment.name == skin.entries[keys[j].entry].attachment.name) {
                        return Fault(Format("the attachment '{}' of the slot {} is there twice (entries {} and {})", Quote(skin.entries[keys[i].entry].attachment.name), keys[i].slot, keys[i].entry,
                                            keys[j].entry));
                    }
                }
            }
            return {};
        }

        Check CheckSkins(const SkeletonData& data) {
            if (data.skins.empty()) {
                return Fault("there is no default skin (skin 0)");
            }
            for (size_t i = 0; i < data.skins.size(); ++i) {
                const SkeletonSkin& skin = data.skins[i];
                const String place = Format("skin {} '{}'", i, Quote(skin.name));
                if (Check named = CheckName(skin.name, "skin"); !named) {
                    return Within(named, Format("skin {}", i));
                }
                if (Check entries = CheckSkinEntries(skin, data.slots.size(), data.bones.size()); !entries) {
                    return Within(entries, place);
                }
                if (Check unique = CheckUniqueAttachments(skin); !unique) {
                    return Within(unique, place);
                }
            }
            return CheckUniqueNames(data.skins, "skin");
        }

        // ---- clips

        Check CheckTime(float time, float previous, bool first, float duration) {
            if (!std::isfinite(time)) {
                return Fault("the time is not a finite number");
            }
            if (time < 0.0f || time > duration) {
                return Fault(Format("the time {} is outside the clip's 0 to {}", time, duration));
            }
            if (!first && time <= previous) {
                return Fault(Format("the time {} does not come after the time {} before it", time, previous));
            }
            return {};
        }

        Check CheckKey(const SkeletonKey& key, bool isColor) {
            const float values[] = {key.v0, key.v1, key.v2, key.v3, key.cx1, key.cy1, key.cx2, key.cy2};
            for (const float value : values) {
                if (!std::isfinite(value)) {
                    return Fault("a value is not a finite number");
                }
            }
            if (!IsKnownEnum(key.curve)) {
                return Fault("the curve is not one of the known ones");
            }
            if (key.curve == SkeletonCurve::Bezier && (key.cx1 < 0.0f || key.cx1 > kBezierMaxControlX || key.cx2 < 0.0f || key.cx2 > kBezierMaxControlX)) {
                return Fault("a bezier control has its time outside 0 to 1");
            }
            if (isColor) {
                for (const float channel : {key.v0, key.v1, key.v2, key.v3}) {
                    if (channel < 0.0f || channel > SkeletonLimits::kMaxColorChannel) {
                        return Fault(Format("the colour channel {} is outside 0 to {}", channel, SkeletonLimits::kMaxColorChannel));
                    }
                }
            }
            return {};
        }

        Check CheckKeys(const Vector<SkeletonKey>& keys, float duration, bool isColor) {
            for (size_t i = 0; i < keys.size(); ++i) {
                const Check time = CheckTime(keys[i].time, i > 0 ? keys[i - 1].time : 0.0f, i == 0, duration);
                if (!time) {
                    return Within(time, Format("key {}", i));
                }
                if (Check key = CheckKey(keys[i], isColor); !key) {
                    return Within(key, Format("key {}", i));
                }
            }
            return {};
        }

        Check CheckAttachmentKeys(const Vector<SkeletonAttachmentKey>& keys, float duration) {
            for (size_t i = 0; i < keys.size(); ++i) {
                const Check time = CheckTime(keys[i].time, i > 0 ? keys[i - 1].time : 0.0f, i == 0, duration);
                if (!time) {
                    return Within(time, Format("key {}", i));
                }
                if (keys[i].name.Length() > SkeletonLimits::kMaxNameBytes) {
                    return Fault(Format("key {} names an attachment of {} bytes, the limit is {}", i, keys[i].name.Length(), SkeletonLimits::kMaxNameBytes));
                }
            }
            return {};
        }

        /// An empty order is the setup order; any other is a permutation of the slots
        Check CheckOrder(const Vector<int32_t>& order, size_t slotCount) {
            if (order.empty()) {
                return {};
            }
            if (order.size() != slotCount) {
                return Fault(Format("the order lists {} slots of {}", order.size(), slotCount));
            }
            Vector<uint8_t> seen(slotCount, 0);
            for (const int32_t slot : order) {
                if (!IsIndex(slot, slotCount)) {
                    return Fault(Format("the order names the slot {}, which does not exist", slot));
                }
                if (seen[static_cast<size_t>(slot)]) {
                    return Fault(Format("the order names the slot {} twice", slot));
                }
                seen[static_cast<size_t>(slot)] = 1;
            }
            return {};
        }

        Check CheckDrawOrder(const SkeletonClip& clip, size_t slotCount) {
            for (size_t i = 0; i < clip.drawOrder.size(); ++i) {
                const SkeletonDrawOrderKey& key = clip.drawOrder[i];
                const Check time = CheckTime(key.time, i > 0 ? clip.drawOrder[i - 1].time : 0.0f, i == 0, clip.duration);
                if (!time) {
                    return Within(time, Format("draw order key {}", i));
                }
                if (Check order = CheckOrder(key.order, slotCount); !order) {
                    return Within(order, Format("draw order key {}", i));
                }
            }
            return {};
        }

        Check CheckEvents(const SkeletonClip& clip) {
            for (size_t i = 0; i < clip.events.size(); ++i) {
                const SkeletonClipEvent& event = clip.events[i];
                if (Check named = CheckName(event.name, "event"); !named) {
                    return Within(named, Format("event {}", i));
                }
                const String place = Format("event {} '{}'", i, Quote(event.name));
                if (!std::isfinite(event.time) || event.time < 0.0f || event.time > clip.duration) {
                    return Fault(Format("{}: the time is not a number from 0 to {}", place, clip.duration));
                }
                if (!std::isfinite(event.floatValue)) {
                    return Fault(Format("{}: the float value is not a finite number", place));
                }
                if (event.stringValue.size() > SkeletonLimits::kMaxNameBytes) {
                    return Fault(Format("{}: the string is {} bytes, the limit is {}", place, event.stringValue.size(), SkeletonLimits::kMaxNameBytes));
                }
            }
            return {};
        }

        Check CheckBoneTimeline(const SkeletonBoneTimeline& timeline, size_t boneCount, float duration) {
            if (!IsIndex(timeline.bone, boneCount)) {
                return Fault(Format("the bone {} does not exist", timeline.bone));
            }
            struct Channel {
                const Vector<SkeletonKey>& keys;
                StringView name;
            };
            const Channel channels[] = {{timeline.rotate, "rotate"}, {timeline.translate, "translate"}, {timeline.scale, "scale"}, {timeline.shear, "shear"}};
            for (const Channel& channel : channels) {
                if (Check keys = CheckKeys(channel.keys, duration, false); !keys) {
                    return Within(keys, Format("{}", channel.name));
                }
            }
            return {};
        }

        Check CheckSlotTimeline(const SkeletonSlotTimeline& timeline, size_t slotCount, float duration) {
            if (!IsIndex(timeline.slot, slotCount)) {
                return Fault(Format("the slot {} does not exist", timeline.slot));
            }
            if (Check color = CheckKeys(timeline.color, duration, true); !color) {
                return Within(color, "color");
            }
            if (Check attachment = CheckAttachmentKeys(timeline.attachment, duration); !attachment) {
                return Within(attachment, "attachment");
            }
            return {};
        }

        Check CheckClip(const SkeletonData& data, const SkeletonClip& clip) {
            if (Check named = CheckName(clip.name, "clip"); !named) {
                return named;
            }
            if (!std::isfinite(clip.duration) || clip.duration < 0.0f || clip.duration > SkeletonLimits::kMaxDuration) {
                return Fault(Format("the duration is not a number from 0 to {} seconds", SkeletonLimits::kMaxDuration));
            }
            for (size_t i = 0; i < clip.boneTimelines.size(); ++i) {
                if (Check timeline = CheckBoneTimeline(clip.boneTimelines[i], data.bones.size(), clip.duration); !timeline) {
                    return Within(timeline, Format("bone timeline {}", i));
                }
            }
            for (size_t i = 0; i < clip.slotTimelines.size(); ++i) {
                if (Check timeline = CheckSlotTimeline(clip.slotTimelines[i], data.slots.size(), clip.duration); !timeline) {
                    return Within(timeline, Format("slot timeline {}", i));
                }
            }
            if (Check order = CheckDrawOrder(clip, data.slots.size()); !order) {
                return order;
            }
            return CheckEvents(clip);
        }

        /// The keys of every channel of the file, counted before any of them is read
        size_t CountKeys(const SkeletonData& data) {
            size_t total = 0;
            for (const SkeletonClip& clip : data.clips) {
                for (const SkeletonBoneTimeline& timeline : clip.boneTimelines) {
                    total += timeline.rotate.size() + timeline.translate.size() + timeline.scale.size() + timeline.shear.size();
                }
                for (const SkeletonSlotTimeline& timeline : clip.slotTimelines) {
                    total += timeline.color.size() + timeline.attachment.size();
                }
                total += clip.drawOrder.size();
            }
            return total;
        }

        /// The events of each clip, bounded apart from the keys: the animator reserves a pass of them per track
        Check CheckEventCounts(const SkeletonData& data) {
            for (size_t i = 0; i < data.clips.size(); ++i) {
                if (data.clips[i].events.size() > SkeletonLimits::kMaxEvents) {
                    return Fault(Format("clip {}: {} events, the limit is {}", i, data.clips[i].events.size(), SkeletonLimits::kMaxEvents));
                }
            }
            return {};
        }

        Check CheckClips(const SkeletonData& data) {
            for (size_t i = 0; i < data.clips.size(); ++i) {
                if (Check clip = CheckClip(data, data.clips[i]); !clip) {
                    return Within(clip, Format("clip {} '{}'", i, Quote(data.clips[i].name)));
                }
            }
            return CheckUniqueNames(data.clips, "clip");
        }

    }  // namespace

    std::expected<void, String> ValidateSkeleton(const SkeletonData& data) {
        if (data.name.Length() > SkeletonLimits::kMaxNameBytes) {
            return Fault(Format("the skeleton has a name of {} bytes, the limit is {}", data.name.Length(), SkeletonLimits::kMaxNameBytes));
        }
        // Limits first: every later loop is bounded by them
        if (Check limits = CheckCount(data.bones.size(), SkeletonLimits::kMaxBones, "bone"); !limits) {
            return limits;
        }
        if (Check limits = CheckCount(data.slots.size(), SkeletonLimits::kMaxSlots, "slot"); !limits) {
            return limits;
        }
        if (Check limits = CheckCount(data.skins.size(), SkeletonLimits::kMaxSkins, "skin"); !limits) {
            return limits;
        }
        if (Check limits = CheckCount(data.clips.size(), SkeletonLimits::kMaxClips, "clip"); !limits) {
            return limits;
        }
        if (Check limits = CheckCount(CountKeys(data), SkeletonLimits::kMaxKeys, "key"); !limits) {
            return limits;
        }
        if (Check limits = CheckEventCounts(data); !limits) {
            return limits;
        }
        if (Check bones = CheckBones(data); !bones) {
            return bones;
        }
        if (Check slots = CheckSlots(data); !slots) {
            return slots;
        }
        if (Check skins = CheckSkins(data); !skins) {
            return skins;
        }
        return CheckClips(data);
    }

}  // namespace BECore

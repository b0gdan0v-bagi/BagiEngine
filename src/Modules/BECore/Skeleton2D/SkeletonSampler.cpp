#include "SkeletonSampler.h"

#include <BECore/Animation/Lerp.h>
#include <BECore/Skeleton2D/SkeletonCurve.h>
#include <cmath>

namespace BECore {

    namespace {

        /// A full turn in degrees
        constexpr float kFullTurn = 360.0f;
        /// The alpha from which an attachment or a draw order, which cannot mix, switches to the new one
        constexpr float kSwitchAlpha = 0.5f;

        Span<const SkeletonKey> KeysOf(const Vector<SkeletonKey>& keys) {
            return {keys.data(), keys.size()};
        }

        unsigned char ToByte(float value) {
            return static_cast<unsigned char>(std::clamp(std::round(value), 0.0f, kColorChannelMax));
        }

        Color ToColor(const SkeletonKeyValues& values) {
            return {ToByte(values.v0), ToByte(values.v1), ToByte(values.v2), ToByte(values.v3)};
        }

        void MoveRotation(SkeletonBoneLocal& local, float target, float alpha) {
            local.rotation = BlendDegrees(local.rotation, target, alpha);
        }

        void MoveTranslation(SkeletonBoneLocal& local, float x, float y, float alpha) {
            local.x = std::lerp(local.x, x, alpha);
            local.y = std::lerp(local.y, y, alpha);
        }

        void MoveScale(SkeletonBoneLocal& local, float x, float y, float alpha) {
            local.scaleX = std::lerp(local.scaleX, x, alpha);
            local.scaleY = std::lerp(local.scaleY, y, alpha);
        }

        void MoveShear(SkeletonBoneLocal& local, float x, float y, float alpha) {
            local.shearX = std::lerp(local.shearX, x, alpha);
            local.shearY = std::lerp(local.shearY, y, alpha);
        }

        /// The last key at or before @p time, or null before the first one
        template <typename TKey>
        const TKey* FindKeyAt(const Vector<TKey>& keys, float time) {
            const auto after = eastl::upper_bound(keys.begin(), keys.end(), time, [](float at, const TKey& key) { return at < key.time; });
            return after == keys.begin() ? nullptr : &*(after - 1);
        }

        void SampleBone(const SkeletonBone& setup, const SkeletonBoneTimeline& timeline, float time, SkeletonBoneLocal& local, float alpha, SkeletonChannelShares::Bone* shares) {
            if (!timeline.rotate.empty()) {
                MoveRotation(local, setup.rotation + SampleKeys(KeysOf(timeline.rotate), time).v0, alpha);
                if (shares) {
                    shares->rotate = 1.0f;
                }
            }
            if (!timeline.translate.empty()) {
                const SkeletonKeyValues offset = SampleKeys(KeysOf(timeline.translate), time);
                MoveTranslation(local, setup.x + offset.v0, setup.y + offset.v1, alpha);
                if (shares) {
                    shares->translate = 1.0f;
                }
            }
            if (!timeline.scale.empty()) {
                const SkeletonKeyValues factor = SampleKeys(KeysOf(timeline.scale), time);
                MoveScale(local, setup.scaleX * factor.v0, setup.scaleY * factor.v1, alpha);
                if (shares) {
                    shares->scale = 1.0f;
                }
            }
            if (!timeline.shear.empty()) {
                const SkeletonKeyValues offset = SampleKeys(KeysOf(timeline.shear), time);
                MoveShear(local, setup.shearX + offset.v0, setup.shearY + offset.v1, alpha);
                if (shares) {
                    shares->shear = 1.0f;
                }
            }
        }

        void SampleSlot(const SkeletonSlotTimeline& timeline, float time, SkeletonPose& pose, float alpha, SkeletonChannelShares::Slot* shares) {
            const size_t slot = static_cast<size_t>(timeline.slot);
            if (!timeline.color.empty()) {
                Color& color = pose.SlotColors()[slot];
                color = Lerp(color, ToColor(SampleKeys(KeysOf(timeline.color), time)), alpha);
                if (shares) {
                    shares->color = 1.0f;
                }
            }
            if (const SkeletonAttachmentKey* key = FindKeyAt(timeline.attachment, time)) {
                if (alpha >= kSwitchAlpha) {
                    pose.SlotAttachments()[slot] = key->name;
                }
                if (shares) {
                    shares->attachment = 1.0f;
                }
            }
        }

        void SampleDrawOrder(const SkeletonClip& clip, float time, SkeletonPose& pose, float alpha, SkeletonChannelShares* shares) {
            const SkeletonDrawOrderKey* key = FindKeyAt(clip.drawOrder, time);
            if (!key) {
                return;
            }
            if (alpha >= kSwitchAlpha) {
                Span<uint32_t> order = pose.DrawOrder();
                for (size_t i = 0; i < order.size(); ++i) {
                    // An empty key is the setup order
                    order[i] = key->order.empty() ? static_cast<uint32_t>(i) : static_cast<uint32_t>(key->order[i]);
                }
            }
            if (shares) {
                shares->drawOrder = 1.0f;
            }
        }

    }  // namespace

    void SkeletonChannelShares::Clear() {
        for (Bone& bone : bones) {
            bone = {};
        }
        for (Slot& slot : slots) {
            slot = {};
        }
        drawOrder = 0.0f;
    }

    float BlendDegrees(float from, float to, float alpha) {
        if (alpha >= 1.0f) {
            return to;
        }
        return from + std::remainder(to - from, kFullTurn) * alpha;
    }

    void SampleClip(const SkeletonData& data, const SkeletonClip& clip, float time, SkeletonPose& pose, float alpha, const SkeletonSampleOptions& options) {
        if (!(alpha > 0.0f)) {
            return;
        }
        alpha = eastl::min(alpha, 1.0f);
        const bool isMasked = !options.boneMask.empty();
        SkeletonChannelShares* shares = options.shares;
        Span<SkeletonBoneLocal> locals = pose.Locals();
        for (const SkeletonBoneTimeline& timeline : clip.boneTimelines) {
            const size_t bone = static_cast<size_t>(timeline.bone);
            if (!isMasked || options.boneMask[bone]) {
                SampleBone(data.bones[bone], timeline, time, locals[bone], alpha, shares ? &shares->bones[bone] : nullptr);
            }
        }
        for (const SkeletonSlotTimeline& timeline : clip.slotTimelines) {
            const size_t slot = static_cast<size_t>(timeline.slot);
            if (!isMasked || options.boneMask[static_cast<size_t>(data.slots[slot].bone)]) {
                SampleSlot(timeline, time, pose, alpha, shares ? &shares->slots[slot] : nullptr);
            }
        }
        if (!isMasked) {
            SampleDrawOrder(clip, time, pose, alpha, shares);
        }
    }

    void BlendPoseInto(SkeletonPose& dst, const SkeletonPose& src, const SkeletonChannelShares& alphas, float scale) {
        Span<SkeletonBoneLocal> to = dst.Locals();
        Span<const SkeletonBoneLocal> from = src.Locals();
        for (size_t i = 0; i < to.size(); ++i) {
            const SkeletonChannelShares::Bone& share = alphas.bones[i];
            if (const float alpha = eastl::min(share.rotate * scale, 1.0f); alpha > 0.0f) {
                MoveRotation(to[i], from[i].rotation, alpha);
            }
            if (const float alpha = eastl::min(share.translate * scale, 1.0f); alpha > 0.0f) {
                MoveTranslation(to[i], from[i].x, from[i].y, alpha);
            }
            if (const float alpha = eastl::min(share.scale * scale, 1.0f); alpha > 0.0f) {
                MoveScale(to[i], from[i].scaleX, from[i].scaleY, alpha);
            }
            if (const float alpha = eastl::min(share.shear * scale, 1.0f); alpha > 0.0f) {
                MoveShear(to[i], from[i].shearX, from[i].shearY, alpha);
            }
        }
        Span<Color> colors = dst.SlotColors();
        Span<PoolString> attachments = dst.SlotAttachments();
        for (size_t i = 0; i < colors.size(); ++i) {
            const SkeletonChannelShares::Slot& share = alphas.slots[i];
            if (const float alpha = eastl::min(share.color * scale, 1.0f); alpha > 0.0f) {
                colors[i] = Lerp(colors[i], src.SlotColors()[i], alpha);
            }
            if (share.attachment * scale >= kSwitchAlpha) {
                attachments[i] = src.SlotAttachments()[i];
            }
        }
        if (alphas.drawOrder * scale >= kSwitchAlpha) {
            Span<uint32_t> order = dst.DrawOrder();
            Span<const uint32_t> source = src.DrawOrder();
            for (size_t i = 0; i < order.size(); ++i) {
                order[i] = source[i];
            }
        }
    }

    void CollectClipEvents(const SkeletonClip& clip, float fromTime, float toTime, bool includeStart, Vector<uint32_t>& out) {
        const size_t first = out.size();
        for (size_t i = 0; i < clip.events.size(); ++i) {
            const float time = clip.events[i].time;
            const bool isAfterStart = time > fromTime || (includeStart && time >= fromTime);
            if (!isAfterStart || !(time <= toTime)) {
                continue;
            }
            // Insertion after the events of the same or an earlier time: the ones of one time stay in the order of the file
            out.push_back(static_cast<uint32_t>(i));
            size_t at = out.size() - 1;
            while (at > first && clip.events[out[at - 1]].time > time) {
                out[at] = out[at - 1];
                --at;
            }
            out[at] = static_cast<uint32_t>(i);
        }
    }

}  // namespace BECore

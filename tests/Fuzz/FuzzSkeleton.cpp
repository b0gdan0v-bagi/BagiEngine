#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>

namespace BECore::Fuzz {

    namespace {

        /// How many clips of a skeleton are played: every step evaluates all the bones, and a file may hold 256 clips
        constexpr size_t kMaxSampledClips = 8;

        /// A step of the animator in seconds, a power of two so the times add up exactly
        constexpr float kStepSeconds = 0.0625f;
        constexpr float kFadeSeconds = 0.5f;

        /**
         * The validator bounds sizes, not magnitudes, so a finite file can overflow in the maths (a scale of 1e30, or a chain of 256 bones
         * whose sheared axes each grow by up to the square root of 2). A result is judged finite only for numbers that cannot: scales
         * within 1, no shear (the axes stay orthogonal, so a chain never grows the map), and coordinates and sizes within this bound.
         */
        constexpr float kTameMagnitude = 1e6f;
        constexpr float kTameWeight = 1e3f;

        bool IsWithin(float value, float bound) {
            return std::abs(value) <= bound;  // false for NaN
        }

        bool IsTame(const SkeletonBoneLocal& local) {
            return IsWithin(local.x, kTameMagnitude) && IsWithin(local.y, kTameMagnitude) && IsWithin(local.rotation, kTameMagnitude) && IsWithin(local.scaleX, 1.0f) && IsWithin(local.scaleY, 1.0f) &&
                   local.shearX == 0.0f && local.shearY == 0.0f;
        }

        bool IsTame(const SkeletonAttachment& attachment) {
            const float numbers[] = {attachment.x, attachment.y, attachment.rotation, attachment.scaleX, attachment.scaleY, attachment.width, attachment.height};
            for (const float number : numbers) {
                if (!IsWithin(number, kTameMagnitude)) {
                    return false;
                }
            }
            for (const float position : attachment.positions) {
                if (!IsWithin(position, kTameMagnitude)) {
                    return false;
                }
            }
            for (const SkeletonInfluence& influence : attachment.influences) {
                if (!IsWithin(influence.x, kTameMagnitude) || !IsWithin(influence.y, kTameMagnitude) || !IsWithin(influence.weight, kTameWeight)) {
                    return false;
                }
            }
            return true;
        }

        bool IsFinite(const Vec2& point) {
            return std::isfinite(point.x) && std::isfinite(point.y);
        }

        bool IsFinite(const Affine2D& map) {
            return IsFinite(map.axisX) && IsFinite(map.axisY) && IsFinite(map.origin);
        }

        /// The sentinel a too small buffer must keep
        constexpr float kUntouched = 7.0f;

        void CheckVertices(const SkeletonData& data, const SkeletonPose& pose, bool isPoseTame) {
            Vector<Vec2> out;
            for (const SkeletonSkin& skin : data.skins) {
                for (const SkeletonSkinEntry& entry : skin.entries) {
                    const SkeletonAttachment& attachment = entry.attachment;
                    const uint32_t count = GetAttachmentVertexCount(attachment);
                    FUZZ_CHECK(attachment.kind != SkeletonAttachmentKind::Region || count == 4);
                    FUZZ_CHECK(attachment.kind != SkeletonAttachmentKind::Mesh || count == attachment.uvs.size() / 2);
                    const auto slot = static_cast<uint32_t>(entry.slot);

                    out.assign(count, Vec2{kUntouched, kUntouched});
                    FUZZ_CHECK(ComputeAttachmentVertices(data, pose, slot, attachment, {out.data(), out.size()}));
                    if (isPoseTame && IsTame(attachment)) {
                        for (const Vec2& vertex : out) {
                            FUZZ_CHECK(IsFinite(vertex));
                        }
                    }

                    if (count != 0) {
                        out.assign(count, Vec2{kUntouched, kUntouched});
                        FUZZ_CHECK(!ComputeAttachmentVertices(data, pose, slot, attachment, {out.data(), count - 1}));
                        for (const Vec2& vertex : out) {
                            FUZZ_CHECK(vertex.x == kUntouched && vertex.y == kUntouched);
                        }
                    }
                }
            }
        }

        /// What a pose must hold whatever the numbers of the file are
        void CheckPose(const SkeletonPose& pose) {
            const SkeletonData& data = pose.Data();
            FUZZ_CHECK(pose.World().size() == data.bones.size());
            FUZZ_CHECK(pose.SlotColors().size() == data.slots.size());
            FUZZ_CHECK(pose.SlotAttachments().size() == data.slots.size());
            FUZZ_CHECK(pose.DrawOrder().size() == data.slots.size());

            Vector<bool> seen(data.slots.size(), false);
            for (const uint32_t slot : pose.DrawOrder()) {
                FUZZ_CHECK(slot < data.slots.size() && !seen[slot]);
                seen[slot] = true;
            }

            bool isTame = true;
            for (const SkeletonBoneLocal& local : pose.Locals()) {
                isTame = isTame && IsTame(local);
            }
            if (isTame) {
                for (const Affine2D& map : pose.World()) {
                    FUZZ_CHECK(IsFinite(map));
                }
            }
            CheckVertices(data, pose, isTame);
        }

        void CheckPassed(const SkeletonData& data, Span<const SkeletonPassedEvent> passed, uint32_t trackCount) {
            for (const SkeletonPassedEvent& event : passed) {
                FUZZ_CHECK(event.track < trackCount);
                FUZZ_CHECK(event.clip < data.clips.size());
                const Vector<SkeletonClipEvent>& events = data.clips[event.clip].events;
                FUZZ_CHECK(event.eventIndex < events.size());
                FUZZ_CHECK(event.name == events[event.eventIndex].name);
            }
        }

        /// Two tracks, the second masked to the bones from the middle of the tree on and cross-fading into each clip, stepped through its start, middle and end
        void PlayClips(const SkeletonData& data) {
            SkeletonPose pose(data);
            pose.ResetToSetup();
            pose.ComputeWorld();
            CheckPose(pose);
            if (data.clips.empty()) {
                return;
            }

            SkeletonAnimator animator(pose);
            const uint32_t overlay = animator.AddTrack();
            animator.SetTrackWeight(overlay, 0.5f);
            if (!data.bones.empty()) {
                const PoolString masked[] = {data.bones[data.bones.size() / 2].name};
                animator.SetTrackMask(overlay, masked);
            }

            const size_t clips = std::min(data.clips.size(), kMaxSampledClips);
            for (size_t i = 0; i < clips; ++i) {
                const auto clip = static_cast<uint32_t>(i);
                const auto before = static_cast<uint32_t>((i + data.clips.size() - 1) % data.clips.size());
                SkeletonPlayback playback;
                playback.clip = clip;
                playback.restart = true;
                animator.Play(0, playback);
                playback.clip = before;
                animator.Play(overlay, playback);
                playback.clip = clip;
                playback.fade = kFadeSeconds;
                animator.Play(overlay, playback);

                const float duration = data.clips[i].duration;
                for (const float time : {0.0f, duration * 0.5f, duration}) {
                    animator.SetTime(0, time);
                    animator.SetTime(overlay, time);
                    const auto passed = animator.Advance(kStepSeconds);
                    CheckPassed(data, passed, animator.GetTrackCount());
                    animator.Evaluate();
                    CheckPose(pose);
                }
            }
            animator.Stop(overlay, kFadeSeconds);
            animator.Stop(0);
            animator.Advance(kStepSeconds);
            animator.Evaluate();
            CheckPose(pose);
        }

        void CheckRead(IDeserializer& deserializer) {
            const std::expected<SkeletonData, String> skeleton = ReadSkeletonData(deserializer);
            if (!skeleton) {
                // One line for the log: the loader writes it after the name of the file
                FUZZ_CHECK(!skeleton.error().empty());
                FUZZ_CHECK(!HasControlCharacter(skeleton.error()));
                return;
            }
            PlayClips(*skeleton);
        }

    }  // namespace

    void FuzzSkeleton(const uint8_t* data, size_t size) {
        XmlDeserializer xml;
        if (xml.LoadFromString(StringView(reinterpret_cast<const char*>(data), size))) {
            CheckRead(xml);
        }

        // Bytes of a file as they are, and under a true header: a mutated header stops at the magic otherwise
        BinaryDeserializer binary;
        if (binary.LoadFromBuffer(data, size)) {
            CheckRead(binary);
        }
        const Vector<uint8_t> repaired = WithTrueBinaryHeader(data, size);
        BinaryDeserializer repairedBinary;
        if (!repaired.empty() && repairedBinary.LoadFromBuffer(repaired)) {
            CheckRead(repairedBinary);
        }
    }

}  // namespace BECore::Fuzz

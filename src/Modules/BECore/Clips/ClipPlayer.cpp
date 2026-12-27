#include "ClipPlayer.h"

#include <BECore/Animation/Timeline.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/Clips/ClipBinder.h>
#include <BECore/Clips/ClipLibrary.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    namespace {

        constexpr StringView kComponentPrefix = "component/";

        /// The targets of a clip, one list per kind of track; a setter holds the whole and an index
        class BoundClip : public RefCountedNonAtomic {
        public:
            template <typename T>
            Vector<ClipBinding::TrackTarget<T>>& Targets() {
                if constexpr (std::is_same_v<T, float>) {
                    return _floats;
                } else if constexpr (std::is_same_v<T, bool>) {
                    return _bools;
                } else if constexpr (std::is_same_v<T, Color>) {
                    return _colors;
                } else if constexpr (std::is_same_v<T, Vec2>) {
                    return _vectors;
                } else {
                    static_assert(std::is_same_v<T, Vec3>);
                    return _turns;
                }
            }

        private:
            Vector<ClipBinding::TrackTarget<float>> _floats;
            Vector<ClipBinding::TrackTarget<bool>> _bools;
            Vector<ClipBinding::TrackTarget<Color>> _colors;
            Vector<ClipBinding::TrackTarget<Vec2>> _vectors;
            Vector<ClipBinding::TrackTarget<Vec3>> _turns;
        };

        /// The sink of `PlayClip`: a sample is written to its field at once
        struct PlainSink {
            IntrusivePtr<BoundClip> bound;

            template <typename T>
            auto MakeSetter(ClipBinding::TrackTarget<T>&& target) {
                Vector<ClipBinding::TrackTarget<T>>& targets = bound->Targets<T>();
                targets.push_back(std::move(target));
                const auto index = static_cast<uint32_t>(targets.size() - 1);
                return [bound = bound, index](const T& value) { bound->Targets<T>()[index].Write(value); };
            }

            /// A plain clip is always audible
            static auto MakeGate() {
                return [] { return true; };
            }
        };

    }  // namespace

    std::expected<ClipPathParts, String> ParseClipPath(StringView path) {
        ClipPathParts parts;
        while (const Optional<ClipBinding::ChildSegment> segment = ClipBinding::TakeChildSegment(path)) {
            if (!segment->closed) {
                return std::unexpected(String("a child segment has no 'component/' after it"));
            }
            if (segment->name.empty()) {
                return std::unexpected(String("a child name is empty"));
            }
            parts.children.push_back(segment->name);
        }
        if (!path.starts_with(kComponentPrefix)) {
            return std::unexpected(String("the path must be '[child/<name>/]*component/<Type>/<property>'"));
        }
        path.remove_prefix(kComponentPrefix.size());
        const size_t end = path.find('/');
        if (end == StringView::npos || end == 0 || end + 1 == path.size()) {
            return std::unexpected(String("the path needs a component type and a property after 'component/'"));
        }
        parts.component = path.substr(0, end);
        parts.property = path.substr(end + 1);
        return parts;
    }

    std::expected<AnimationClip, String> ClipBinding::AdmitNestedClip(BindScope& scope, const ClipSubTrack& subTrack, size_t depth) {
        if (!ClipLimits::IsValidSubTrackSpeed(subTrack.speed)) {
            return std::unexpected(Format("the speed {} is not in {} to {}", subTrack.speed, ClipLimits::kMinSubTrackSpeed, ClipLimits::kMaxSubTrackSpeed));
        }
        if (depth > ClipLimits::kMaxNestingDepth) {
            return std::unexpected(Format("clips are nested deeper than {} levels (does a clip name itself?)", ClipLimits::kMaxNestingDepth));
        }
        if (scope.nestedAsked >= ClipLimits::kMaxNestedPerPlay) {
            return std::unexpected(Format("a play holds at most {} nested clips", ClipLimits::kMaxNestedPerPlay));
        }
        ++scope.nestedAsked;
        const ConfigManager& configs = scope.configs != nullptr ? *scope.configs : CoreManager::GetConfigManager();
        auto loaded = ReadClipConfig(configs, StringView(subTrack.clip.data(), subTrack.clip.size()));
        if (!loaded.has_value()) {
            String reason;
            for (const String& message : loaded.error()) {
                reason += reason.empty() ? "" : "; ";
                reason += message;
            }
            return std::unexpected(std::move(reason));
        }
        return std::move(*loaded);
    }

    namespace {

        /// The faults of @p clip's tracks, then of its sub-tracks and, for each that plays, of the nested clip, in the order `BindClip` binds them
        void CheckInto(Vector<ClipTrackFault>& faults, const SceneNode& root, const AnimationClip& clip, StringView clipName, ClipBinding::BindScope& scope, size_t depth) {
            for (size_t index = 0; index < clip.tracks.size(); ++index) {
                const ClipTrack& track = clip.tracks[index];
                const StringView path(track.path.data(), track.path.size());
                String reason;
                if (track.keys.empty()) {
                    reason = String(ClipBinding::kNoKeyReason);
                } else {
                    // Only whether it resolves is wanted: the target, and the component it holds, are dropped at once
                    const auto failure = [&reason](const auto& target) {
                        if (!target.has_value()) {
                            reason = target.error();
                        }
                    };
                    switch (track.kind) {
                        case ClipTrackKind::Float:
                            failure(ClipBinding::ResolveTarget<float>(root, path));
                            break;
                        case ClipTrackKind::Bool:
                            failure(ClipBinding::ResolveTarget<bool>(root, path));
                            break;
                        case ClipTrackKind::Color:
                            failure(ClipBinding::ResolveTarget<Color>(root, path));
                            break;
                        case ClipTrackKind::Vec2:
                            failure(ClipBinding::ResolveTarget<Vec2>(root, path));
                            break;
                        case ClipTrackKind::Rotation:
                            failure(ClipBinding::ResolveTarget<Vec3>(root, path));
                            break;
                    }
                }
                if (!reason.empty()) {
                    faults.push_back(ClipTrackFault{.track = index, .path = track.path, .reason = std::move(reason), .clip = String(clipName)});
                }
            }
            for (size_t index = 0; index < clip.subTracks.size(); ++index) {
                const ClipSubTrack& subTrack = clip.subTracks[index];
                if (subTrack.kind == ClipSubTrackKind::Particle) {
                    if (const auto emitter = ClipBinding::ResolveParticleTarget(root, StringView(subTrack.target.data(), subTrack.target.size())); !emitter.has_value()) {
                        faults.push_back(ClipTrackFault{.track = ClipTrackFault::kNone, .path = subTrack.target, .reason = emitter.error(), .clip = String(clipName), .subTrack = index});
                    }
                    continue;
                }
                if (subTrack.kind == ClipSubTrackKind::Sound) {
                    if (Optional<String> problem = ClipBinding::SoundTargetProblem(StringView(subTrack.target.data(), subTrack.target.size()))) {
                        faults.push_back(ClipTrackFault{.track = ClipTrackFault::kNone, .path = subTrack.target, .reason = std::move(*problem), .clip = String(clipName), .subTrack = index});
                    }
                    continue;
                }
                auto nested = ClipBinding::AdmitNestedClip(scope, subTrack, depth + 1);
                if (nested.has_value()) {
                    CheckInto(faults, root, *nested, StringView(subTrack.clip.data(), subTrack.clip.size()), scope, depth + 1);
                } else {
                    faults.push_back(ClipTrackFault{.track = ClipTrackFault::kNone, .path = subTrack.clip, .reason = std::move(nested.error()), .clip = String(clipName), .subTrack = index});
                }
            }
        }

    }  // namespace

    Vector<ClipTrackFault> CheckClip(const SceneNode& root, const AnimationClip& clip, const ConfigManager* configs) {
        Vector<ClipTrackFault> faults;
        ClipBinding::BindScope scope{configs};
        CheckInto(faults, root, clip, {}, scope, 0);
        return faults;
    }

    IntrusivePtr<TweenHandle> PlayClip(TweenManager& tweens, SceneNode& root, const AnimationClip& clip, ClipPlayOptions options, ClipBindReport* report) {
        PlainSink sink{New<BoundClip>()};
        Timeline timeline;
        ClipBinding::BindScope scope{options.configs};
        const ClipBindReport counts = ClipBinding::BindClip(timeline, sink, root, clip, options.name, scope);
        if (report != nullptr) {
            *report = counts;
        }
        return tweens.Play(std::move(timeline), options.delay, std::move(options.onComplete), std::move(options.onCancel));
    }

}  // namespace BECore

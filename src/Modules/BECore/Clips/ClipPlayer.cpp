#include "ClipPlayer.h"

#include <BECore/Animation/Timeline.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/Clips/ClipBinder.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    namespace {

        constexpr StringView kChildPrefix = "child/";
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
                } else {
                    static_assert(std::is_same_v<T, Vec2>);
                    return _vectors;
                }
            }

        private:
            Vector<ClipBinding::TrackTarget<float>> _floats;
            Vector<ClipBinding::TrackTarget<bool>> _bools;
            Vector<ClipBinding::TrackTarget<Color>> _colors;
            Vector<ClipBinding::TrackTarget<Vec2>> _vectors;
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
        while (path.starts_with(kChildPrefix)) {
            path.remove_prefix(kChildPrefix.size());
            const size_t end = path.find('/');
            if (end == StringView::npos || end == 0) {
                return std::unexpected(String(end == 0 ? "a child name is empty" : "a child segment has no 'component/' after it"));
            }
            parts.children.push_back(path.substr(0, end));
            path.remove_prefix(end + 1);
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

    Vector<ClipTrackFault> CheckClip(const SceneNode& root, const AnimationClip& clip) {
        Vector<ClipTrackFault> faults;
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
                }
            }
            if (!reason.empty()) {
                faults.push_back(ClipTrackFault{index, track.path, std::move(reason)});
            }
        }
        return faults;
    }

    IntrusivePtr<TweenHandle> PlayClip(TweenManager& tweens, SceneNode& root, const AnimationClip& clip, ClipPlayOptions options, ClipBindReport* report) {
        PlainSink sink{New<BoundClip>()};
        Timeline timeline;
        const ClipBindReport counts = ClipBinding::BindClip(timeline, sink, root, clip, options.name);
        if (report != nullptr) {
            *report = counts;
        }
        return tweens.Play(std::move(timeline), options.delay, std::move(options.onComplete), std::move(options.onCancel));
    }

}  // namespace BECore

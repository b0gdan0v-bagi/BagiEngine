#include "ClipPlayer.h"

#include <BECore/Animation/Timeline.h>
#include <BECore/Animation/TweenManager.h>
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
        constexpr StringView kUnnamedClip = "(unnamed)";
        constexpr StringView kNoKeyReason = "the track has no key";

        /// One field a track writes: the component is held so the field outlives the node's membership of the scene
        template <typename T>
        struct TrackTarget {
            IntrusivePtr<IComponent> component;
            void* object = nullptr;
            CompiledProperty<T> property;
            String field;  ///< the top-level field of the path, kept as text so a write formats nothing

            void Write(const T& value) const {
                if (property.Set(object, value)) {
                    component->OnPropertyWritten(StringView(field.data(), field.size()));
                }
            }
        };

        /// The targets of a clip, one list per kind of track; a setter holds the whole and an index
        class BoundClip : public RefCountedNonAtomic {
        public:
            template <typename T>
            Vector<TrackTarget<T>>& Targets() {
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
            Vector<TrackTarget<float>> _floats;
            Vector<TrackTarget<bool>> _bools;
            Vector<TrackTarget<Color>> _colors;
            Vector<TrackTarget<Vec2>> _vectors;
        };

        /// The node @p parts names below @p root, or why it is not there
        std::expected<const SceneNode*, String> FindNode(const SceneNode& root, const ClipPathParts& parts) {
            const SceneNode* node = &root;
            for (const StringView name : parts.children) {
                const SceneNode* found = nullptr;
                for (const IntrusivePtr<SceneNode>& child : node->GetChildren()) {
                    if (child->GetName().ToStringView() == name) {
                        found = child.Get();
                        break;
                    }
                }
                if (found == nullptr) {
                    return std::unexpected(Format("there is no child '{}'", name));
                }
                node = found;
            }
            return node;
        }

        StringView TopLevelField(StringView property) {
            return property.substr(0, property.find_first_of(".["));
        }

        /// Resolves @p path to a field of type @p T below @p root: the one place that says what a track can write, shared by `PlayClip` and
        /// `CheckClip` so that the two cannot drift. Reads the tree only; the target holds its component
        template <typename T>
        std::expected<TrackTarget<T>, String> ResolveTarget(const SceneNode& root, StringView path) {
            const auto parts = ParseClipPath(path);
            if (!parts.has_value()) {
                return std::unexpected(parts.error());
            }
            const auto node = FindNode(root, *parts);
            if (!node.has_value()) {
                return std::unexpected(node.error());
            }
            IntrusivePtr<IComponent> component = (*node)->GetComponent(parts->component);
            if (!component) {
                return std::unexpected(Format("the node has no component '{}'", parts->component));
            }
            const TypedRef object = TypedRef::Of(*component);
            if (!object) {
                return std::unexpected(Format("the type '{}' is not registered", parts->component));
            }
            auto property = CompileProperty<T>(*object.type, parts->property);
            if (!property.has_value()) {
                return std::unexpected(property.error().message);
            }
            // CompiledProperty::Set refuses these in silence, which for a track would be a clip that does nothing: say it here
            if (const auto compiled = CompilePath(*object.type, parts->property); compiled.has_value() && (compiled->readOnly || compiled->hidden)) {
                return std::unexpected(Format("the field is {}", compiled->readOnly ? "readonly" : "hidden"));
            }
            return TrackTarget<T>{std::move(component), object.Address(), *property, String(TopLevelField(parts->property))};
        }

        /// Binds @p path as `ResolveTarget` does: the target is added to @p bound and its index returned, or the reason it cannot be
        template <typename T>
        std::expected<uint32_t, String> BindTarget(BoundClip& bound, const SceneNode& root, StringView path) {
            auto target = ResolveTarget<T>(root, path);
            if (!target.has_value()) {
                return std::unexpected(std::move(target.error()));
            }
            Vector<TrackTarget<T>>& targets = bound.Targets<T>();
            targets.push_back(std::move(*target));
            return static_cast<uint32_t>(targets.size() - 1);
        }

        /// A hold from time zero to the first key, so a seek before it still writes the first key, then a stretch from each key to the next
        template <typename T, typename TValueOf>
        void AddValueTrack(Timeline& timeline, const IntrusivePtr<BoundClip>& bound, uint32_t index, const ClipTrack& track, TValueOf valueOf) {
            const auto setter = [bound, index](const T& value) { bound->Targets<T>()[index].Write(value); };
            const T first = valueOf(track.keys.front());
            timeline.Insert<T>(0.0f, first, first, {.duration = track.keys.front().time}, setter);
            for (size_t i = 0; i + 1 < track.keys.size(); ++i) {
                const ClipKey& from = track.keys[i];
                const ClipKey& to = track.keys[i + 1];
                timeline.Insert<T>(from.time, valueOf(from), valueOf(to), {.duration = to.time - from.time, .ease = from.ease}, setter);
            }
        }

        /// A step: a stretch writes the value of its first key until its end, where it writes the second. The progress is linear so that only
        /// the exact end reaches 1 (an overshooting ease would flip the value early)
        void AddBoolTrack(Timeline& timeline, const IntrusivePtr<BoundClip>& bound, uint32_t index, const ClipTrack& track) {
            const auto stretch = [&timeline, &bound, index](float at, float duration, bool low, bool high) {
                timeline.Insert<float>(at, 0.0f, 1.0f, {.duration = duration},
                                       [bound, index, low, high](const float& progress) { bound->Targets<bool>()[index].Write(progress >= 1.0f ? high : low); });
            };
            const bool first = track.keys.front().on;
            stretch(0.0f, track.keys.front().time, first, first);
            for (size_t i = 0; i + 1 < track.keys.size(); ++i) {
                stretch(track.keys[i].time, track.keys[i + 1].time - track.keys[i].time, track.keys[i].on, track.keys[i + 1].on);
            }
        }

        /// Binds track @p trackIndex into @p bound and @p timeline; the reason it cannot be, else nothing
        Optional<String> BindTrack(Timeline& timeline, const IntrusivePtr<BoundClip>& bound, const SceneNode& root, const ClipTrack& track) {
            const StringView path(track.path.data(), track.path.size());
            switch (track.kind) {
                case ClipTrackKind::Float: {
                    const auto index = BindTarget<float>(*bound, root, path);
                    if (!index.has_value()) {
                        return index.error();
                    }
                    AddValueTrack<float>(timeline, bound, *index, track, [](const ClipKey& key) { return key.value; });
                    break;
                }
                case ClipTrackKind::Bool: {
                    const auto index = BindTarget<bool>(*bound, root, path);
                    if (!index.has_value()) {
                        return index.error();
                    }
                    AddBoolTrack(timeline, bound, *index, track);
                    break;
                }
                case ClipTrackKind::Color: {
                    const auto index = BindTarget<Color>(*bound, root, path);
                    if (!index.has_value()) {
                        return index.error();
                    }
                    AddValueTrack<Color>(timeline, bound, *index, track, [](const ClipKey& key) { return key.color; });
                    break;
                }
                case ClipTrackKind::Vec2: {
                    const auto index = BindTarget<Vec2>(*bound, root, path);
                    if (!index.has_value()) {
                        return index.error();
                    }
                    AddValueTrack<Vec2>(timeline, bound, *index, track, [](const ClipKey& key) { return Vec2{key.value, key.valueY}; });
                    break;
                }
            }
            return {};
        }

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
                reason = String(kNoKeyReason);
            } else {
                // Only whether it resolves is wanted: the target, and the component it holds, are dropped at once
                const auto failure = [&reason](const auto& target) {
                    if (!target.has_value()) {
                        reason = target.error();
                    }
                };
                switch (track.kind) {
                    case ClipTrackKind::Float:
                        failure(ResolveTarget<float>(root, path));
                        break;
                    case ClipTrackKind::Bool:
                        failure(ResolveTarget<bool>(root, path));
                        break;
                    case ClipTrackKind::Color:
                        failure(ResolveTarget<Color>(root, path));
                        break;
                    case ClipTrackKind::Vec2:
                        failure(ResolveTarget<Vec2>(root, path));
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
        const IntrusivePtr<BoundClip> bound = New<BoundClip>();
        Timeline timeline;
        ClipBindReport counts;
        for (size_t index = 0; index < clip.tracks.size(); ++index) {
            const ClipTrack& track = clip.tracks[index];
            if (track.keys.empty()) {
                ++counts.skipped;
                LOG_ERROR("Clip '{}': track {} ('{}'): {}", options.name.empty() ? kUnnamedClip : options.name, index, track.path, kNoKeyReason);
                continue;
            }
            if (const Optional<String> problem = BindTrack(timeline, bound, root, track)) {
                ++counts.skipped;
                LOG_ERROR("Clip '{}': track {} ('{}'): {}", options.name.empty() ? kUnnamedClip : options.name, index, track.path, *problem);
            } else {
                ++counts.resolved;
            }
        }
        if (clip.loop) {
            timeline.RepeatForever();
        } else {
            timeline.Repeat(clip.repeat);
        }
        timeline.Yoyo(clip.yoyo);
        if (clip.frameClass.has_value()) {
            timeline.SetFrameClass(*clip.frameClass);
        }
        if (report != nullptr) {
            *report = counts;
        }
        return tweens.Play(std::move(timeline), options.delay, std::move(options.onComplete), std::move(options.onCancel));
    }

}  // namespace BECore

#pragma once

// Internal to Clips/ (ClipPlayer.cpp, ClipMixer.cpp): not part of the API, nothing outside this folder includes it.
//
// Turns the tracks of an AnimationClip into the clips of one Timeline. Everything that is not "where does a sample go" is here, once, so the
// plain player and the mixer resolve a path the same way, log the same text and build the same timeline. A sink says where a sample goes.

#include <BECore/Animation/Timeline.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore::ClipBinding {

    inline constexpr StringView kUnnamedClip = "(unnamed)";
    inline constexpr StringView kNoKeyReason = "the track has no key";

    /// One field a track writes: the component is held so the field outlives the node's membership of the scene
    template <typename T>
    struct TrackTarget {
        IntrusivePtr<IComponent> component;
        void* object = nullptr;
        CompiledProperty<T> property;
        String field;  ///< the top-level field of the path, kept as text so a write formats nothing

        /// The checked write (`readonly`, `hidden` and `range` refuse in silence), then the component hears of it
        void Write(const T& value) const {
            if (property.Set(object, value)) {
                component->OnPropertyWritten(StringView(field.data(), field.size()));
            }
        }
    };

    /// The node @p parts names below @p root, or why it is not there
    inline std::expected<const SceneNode*, String> FindNode(const SceneNode& root, const ClipPathParts& parts) {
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

    inline StringView TopLevelField(StringView property) {
        return property.substr(0, property.find_first_of(".["));
    }

    /// Resolves @p path to a field of type @p T below @p root: the one place that says what a track can write, shared by `PlayClip`, `CheckClip`
    /// and the mixer so that they cannot drift. Reads the tree only; the target holds its component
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

    /// A hold from time zero to the first key, so a seek before it still writes the first key, then a stretch from each key to the next
    template <typename T, typename TSetter, typename TValueOf>
    void AddValueTrack(Timeline& timeline, const TSetter& setter, const ClipTrack& track, TValueOf valueOf) {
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
    template <typename TSetter>
    void AddBoolTrack(Timeline& timeline, const TSetter& setter, const ClipTrack& track) {
        const auto stretch = [&timeline, &setter](float at, float duration, bool low, bool high) {
            timeline.Insert<float>(at, 0.0f, 1.0f, {.duration = duration}, [setter, low, high](const float& progress) { setter(progress >= 1.0f ? high : low); });
        };
        const bool first = track.keys.front().on;
        stretch(0.0f, track.keys.front().time, first, first);
        for (size_t i = 0; i + 1 < track.keys.size(); ++i) {
            stretch(track.keys[i].time, track.keys[i + 1].time - track.keys[i].time, track.keys[i].on, track.keys[i + 1].on);
        }
    }

    /// Binds one track of kind @p T: the sink turns the resolved target into the setter the clips call
    template <typename T, typename TSink, typename TAdd>
    Optional<String> BindKind(TSink& sink, const SceneNode& root, const ClipTrack& track, TAdd add) {
        auto target = ResolveTarget<T>(root, StringView(track.path.data(), track.path.size()));
        if (!target.has_value()) {
            return std::move(target.error());
        }
        add(sink.template MakeSetter<T>(std::move(*target)));
        return {};
    }

    /// Binds @p track into @p timeline; the reason it cannot be, else nothing.
    ///
    /// @p sink has `MakeSetter<T>(TrackTarget<T>&&)` for each of `float`, `bool`, `Color` and `Vec2`: a copyable callable taking `const T&` whose
    /// capture is one counted pointer (a tween setter holds `from`, `to` and the setter in `kTweenApplyBytes`)
    template <typename TSink>
    Optional<String> BindTrack(Timeline& timeline, TSink& sink, const SceneNode& root, const ClipTrack& track) {
        switch (track.kind) {
            case ClipTrackKind::Float:
                return BindKind<float>(sink, root, track, [&](auto setter) { AddValueTrack<float>(timeline, setter, track, [](const ClipKey& key) { return key.value; }); });
            case ClipTrackKind::Bool:
                return BindKind<bool>(sink, root, track, [&](auto setter) { AddBoolTrack(timeline, setter, track); });
            case ClipTrackKind::Color:
                return BindKind<Color>(sink, root, track, [&](auto setter) { AddValueTrack<Color>(timeline, setter, track, [](const ClipKey& key) { return key.color; }); });
            case ClipTrackKind::Vec2:
                return BindKind<Vec2>(sink, root, track, [&](auto setter) { AddValueTrack<Vec2>(timeline, setter, track, [](const ClipKey& key) { return Vec2{key.value, key.valueY}; }); });
        }
        return {};
    }

    /// Binds every track of @p clip into @p timeline (one `LOG_ERROR` per track that cannot be, `Clip '<name>': track <i> ('<path>'): <why>`) and
    /// sets the timeline's repeat, yoyo and frame class from the clip
    template <typename TSink>
    ClipBindReport BindClip(Timeline& timeline, TSink& sink, const SceneNode& root, const AnimationClip& clip, StringView name) {
        ClipBindReport counts;
        for (size_t index = 0; index < clip.tracks.size(); ++index) {
            const ClipTrack& track = clip.tracks[index];
            if (track.keys.empty()) {
                ++counts.skipped;
                LOG_ERROR("Clip '{}': track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, track.path, kNoKeyReason);
                continue;
            }
            if (const Optional<String> problem = BindTrack(timeline, sink, root, track)) {
                ++counts.skipped;
                LOG_ERROR("Clip '{}': track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, track.path, *problem);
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
        return counts;
    }

}  // namespace BECore::ClipBinding

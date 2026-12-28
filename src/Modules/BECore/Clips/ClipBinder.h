#pragma once

// Internal to Clips/ (ClipPlayer.cpp, ClipMixer.cpp): not part of the API, nothing outside this folder includes it.
//
// Turns the tracks of an AnimationClip into the clips of one Timeline. Everything that is not "where does a sample go" is here, once, so the
// plain player and the mixer resolve a path the same way, log the same text and build the same timeline. A sink says where a sample goes.

#include <BECore/Animation/Timeline.h>
#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/Clips/ClipEvents.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/Logger.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/QuatDegrees.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore::ClipBinding {

    inline constexpr StringView kChildPrefix = "child/";
    inline constexpr StringView kUnnamedClip = "(unnamed)";
    inline constexpr StringView kNoKeyReason = "the track has no key";

    /// What one play shares between a clip and the clips it names: where a nested clip is read from, and how many were asked for. One counter
    /// for the whole play, so that a fan-out and a clip that names itself are cut by the same limit
    struct BindScope {
        const ConfigManager* configs = nullptr;  ///< null: the game's (`CoreManager::GetConfigManager()`, asked at the first nested clip)
        size_t nestedAsked = 0;
    };

    /// The clip @p subTrack names, or why it is not played: a speed out of bounds, a depth past `ClipLimits::kMaxNestingDepth` (@p depth is the
    /// nested clip's own), more than `kMaxNestedPerPlay` asked for in this play, or a config that cannot be read. `BindClip` and `CheckClip`
    /// both ask it, so that what the check says is what the play does. Nothing is logged
    [[nodiscard]] std::expected<AnimationClip, String> AdmitNestedClip(BindScope& scope, const ClipSubTrack& subTrack, size_t depth);

    /// What a sample becomes in its field. A `Rotation` track samples three angles, so that each is interpolated and blended on its own
    /// (350 to 370 is 20 degrees); the turn is made of them at the write
    template <typename T>
    const T& ToField(const T& sample) {
        return sample;
    }
    inline Quat ToField(const Vec3& degrees) {
        return QuatFromEulerDegrees(degrees);
    }

    /// The type of the field a sample of @p T is written to
    template <typename T>
    using FieldOf = std::remove_cvref_t<decltype(ToField(std::declval<const T&>()))>;

    /// One field a track writes samples of @p T to: the component is held so the field outlives the node's membership of the scene
    template <typename T>
    struct TrackTarget {
        IntrusivePtr<IComponent> component;
        void* object = nullptr;
        CompiledProperty<FieldOf<T>> property;
        String field;  ///< the top-level field of the path, kept as text so a write formats nothing

        /// The checked write (`readonly`, `hidden` and `range` refuse in silence), then the component hears of it
        void Write(const T& value) const {
            if (property.Set(object, ToField(value))) {
                component->OnPropertyWritten(StringView(field.data(), field.size()));
            }
        }
    };

    /// One `child/<name>` segment of a path
    struct ChildSegment {
        StringView name;      ///< may be empty
        bool closed = false;  ///< a `/` followed the name
    };

    /// Takes the segment that @p path starts with off it, its `/` included; nothing, and @p path as it was, when it starts with none
    inline Optional<ChildSegment> TakeChildSegment(StringView& path) {
        if (!path.starts_with(kChildPrefix)) {
            return std::nullopt;
        }
        path.remove_prefix(kChildPrefix.size());
        const size_t end = path.find('/');
        const ChildSegment segment{path.substr(0, end), end != StringView::npos};
        path.remove_prefix(segment.closed ? end + 1 : path.size());
        return segment;
    }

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

    /// The emitter of the node @p target names below @p root (`child/<name>[/child/<name>]*`, empty is @p root itself), or why there is none. The
    /// one resolution of a `Particle` sub-track, so `PlayClip` and `CheckClip` cannot drift. Reads the tree only
    inline std::expected<IntrusivePtr<ParticleEmitterBaseComponent>, String> ResolveParticleTarget(const SceneNode& root, StringView target) {
        ClipPathParts parts;
        for (StringView rest = target; !rest.empty();) {
            const Optional<ChildSegment> segment = TakeChildSegment(rest);
            if (!segment) {
                return std::unexpected(String("the target must be empty or 'child/<name>[/child/<name>]*'"));
            }
            if (segment->name.empty()) {
                return std::unexpected(String("a child name is empty"));
            }
            parts.children.push_back(segment->name);
            if (segment->closed && rest.empty()) {
                return std::unexpected(String("the target ends with a '/'"));
            }
        }
        const auto node = FindNode(root, parts);
        if (!node.has_value()) {
            return std::unexpected(node.error());
        }
        // `GetComponent` matches the exact type, so each kind of emitter is asked for by name
        if (IntrusivePtr<ParticleEmitterComponent> emitter = (*node)->GetComponent<ParticleEmitterComponent>()) {
            return emitter;
        }
        if (IntrusivePtr<ParticleEmitter3DComponent> emitter = (*node)->GetComponent<ParticleEmitter3DComponent>()) {
            return emitter;
        }
        return std::unexpected(String("the node has no ParticleEmitterComponent or ParticleEmitter3DComponent"));
    }

    /// Why the sound file @p target cannot be played, or nothing: the one test `PlayClip` and `CheckClip` share (a file is looked for, not decoded)
    inline Optional<String> SoundTargetProblem(StringView target) {
        if (!CoreManager::GetFileSystem().Exists(target)) {
            return String("there is no such sound file");
        }
        return {};
    }

    inline StringView TopLevelField(StringView property) {
        return property.substr(0, property.find_first_of(".["));
    }

    /// Resolves @p path to the field that takes samples of @p T below @p root: the one place that says what a track can write, shared by `PlayClip`, `CheckClip`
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
        auto property = CompileProperty<FieldOf<T>>(*object.type, parts->property);
        if (!property.has_value()) {
            return std::unexpected(property.error().message);
        }
        // CompiledProperty::Set refuses these in silence, which for a track would be a clip that does nothing: say it here
        if (const auto compiled = CompilePath(*object.type, parts->property); compiled.has_value() && (compiled->readOnly || compiled->hidden)) {
            return std::unexpected(Format("the field is {}", compiled->readOnly ? "readonly" : "hidden"));
        }
        return TrackTarget<T>{std::move(component), object.Address(), *property, String(TopLevelField(parts->property))};
    }

    /// A hold from time zero to the first key, so a seek before it still writes the first key, then a stretch from each key to the next.
    /// Every time of the clip is multiplied by @p timeScale (a nested clip played at a speed: `1 / speed`); at 1 the times are the clip's own
    template <typename T, typename TSetter, typename TValueOf>
    void AddValueTrack(Timeline& timeline, const TSetter& setter, const ClipTrack& track, TValueOf valueOf, float timeScale = 1.0f) {
        const T first = valueOf(track.keys.front());
        timeline.Insert<T>(0.0f, first, first, {.duration = track.keys.front().time * timeScale}, setter);
        for (size_t i = 0; i + 1 < track.keys.size(); ++i) {
            const ClipKey& from = track.keys[i];
            const ClipKey& to = track.keys[i + 1];
            timeline.Insert<T>(from.time * timeScale, valueOf(from), valueOf(to), {.duration = (to.time - from.time) * timeScale, .ease = from.ease}, setter);
        }
    }

    /// A step: a stretch writes the value of its first key until its end, where it writes the second. The progress is linear so that only
    /// the exact end reaches 1 (an overshooting ease would flip the value early)
    template <typename TSetter>
    void AddBoolTrack(Timeline& timeline, const TSetter& setter, const ClipTrack& track, float timeScale = 1.0f) {
        const auto stretch = [&timeline, &setter](float at, float duration, bool low, bool high) {
            timeline.Insert<float>(at, 0.0f, 1.0f, {.duration = duration}, [setter, low, high](const float& progress) { setter(progress >= 1.0f ? high : low); });
        };
        const bool first = track.keys.front().on;
        stretch(0.0f, track.keys.front().time * timeScale, first, first);
        for (size_t i = 0; i + 1 < track.keys.size(); ++i) {
            stretch(track.keys[i].time * timeScale, (track.keys[i + 1].time - track.keys[i].time) * timeScale, track.keys[i].on, track.keys[i + 1].on);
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
    /// @p sink has `MakeSetter<T>(TrackTarget<T>&&)` for each of `float`, `bool`, `Color`, `Vec2` and `Vec3`: a copyable callable taking `const T&` whose
    /// capture is one counted pointer (a tween setter holds `from`, `to` and the setter in `kTweenApplyBytes`), and `MakeGate()` (`BindEvents`)
    template <typename TSink>
    Optional<String> BindTrack(Timeline& timeline, TSink& sink, const SceneNode& root, const ClipTrack& track, float timeScale) {
        switch (track.kind) {
            case ClipTrackKind::Float:
                return BindKind<float>(sink, root, track, [&](auto setter) { AddValueTrack<float>(timeline, setter, track, [](const ClipKey& key) { return key.value; }, timeScale); });
            case ClipTrackKind::Bool:
                return BindKind<bool>(sink, root, track, [&](auto setter) { AddBoolTrack(timeline, setter, track, timeScale); });
            case ClipTrackKind::Color:
                return BindKind<Color>(sink, root, track, [&](auto setter) { AddValueTrack<Color>(timeline, setter, track, [](const ClipKey& key) { return key.color; }, timeScale); });
            case ClipTrackKind::Vec2:
                return BindKind<Vec2>(sink, root, track, [&](auto setter) { AddValueTrack<Vec2>(timeline, setter, track, [](const ClipKey& key) { return Vec2{key.value, key.valueY}; }, timeScale); });
            case ClipTrackKind::Rotation:
                return BindKind<Vec3>(sink, root, track,
                                      [&](auto setter) { AddValueTrack<Vec3>(timeline, setter, track, [](const ClipKey& key) { return Vec3{key.value, key.valueY, key.valueZ}; }, timeScale); });
        }
        return {};
    }

    /// One callback clip per event of @p clip, at its time times @p timeScale. @p sink's `MakeGate()` is asked when an event fires: false is
    /// silence (a muted layer), and the gate is copied into every callback, so it must stay valid as long as the timeline can run
    template <typename TSink>
    size_t BindEvents(Timeline& timeline, TSink& sink, const SceneNode& root, const AnimationClip& clip, StringView name, float timeScale) {
        const PoolString clipName = name.empty() ? PoolString() : PoolString::Intern(name);
        const PoolString nodeName = root.GetName();
        for (const ClipEventKey& event : clip.events) {
            const PoolString eventName = PoolString::Intern(StringView(event.name.data(), event.name.size()));
            timeline.InsertCallback(event.time * timeScale, [gate = sink.MakeGate(), eventName, clipName, nodeName, value = event.value] {
                if (gate()) {
                    AnimationEvents::ClipEvent::Emit(eventName, value, clipName, nodeName);
                }
            });
        }
        return clip.events.size();
    }

    template <typename TSink>
    ClipBindReport BindClip(Timeline& timeline, TSink& sink, const SceneNode& root, const AnimationClip& clip, StringView name, BindScope& scope, float timeScale = 1.0f, size_t depth = 0);

    /// What the setter of a `Particle` sub-track writes to: the emitter plays while the progress of the stretch is inside (0, 1) and the gate
    /// is open, and for one update when a step jumps over the stretch. It stops an emitter it started when it dies, which is when the timeline
    /// does, however that ends: a clip cancelled in the middle of its stretch would leave a looping effect running for ever. Never `Clear()`s:
    /// the particles alive finish
    template <typename TGate>
    class ParticleStretch : public RefCountedNonAtomic {
    public:
        ParticleStretch(IntrusivePtr<ParticleEmitterBaseComponent> emitter, TGate gate) : _emitter(std::move(emitter)), _gate(std::move(gate)) {}

        ~ParticleStretch() override {
            if (_emitting) {
                _emitter->Stop();
            }
        }

        void Apply(float progress) {
            const bool want = progress > 0.0f && progress < 1.0f && _gate();
            if (want == _emitting) {
                return;
            }
            _emitting = want;
            if (want) {
                _emitter->Play();
            } else {
                _emitter->Stop();
            }
        }

        /// A step passed the whole stretch: the emitter plays for its next update. Nothing is stopped later, not by the destructor either
        void Jumped() {
            if (_gate()) {
                _emitter->PlayOneStep();
            }
        }

    private:
        IntrusivePtr<ParticleEmitterBaseComponent> _emitter;
        TGate _gate;
        bool _emitting = false;
    };

    /// A callback at `start` times @p timeScale that plays the sound of @p subTrack once, as an event fires: once per iteration, mirrored on a
    /// `yoyo`'s backward leg, never on a `Seek`, and not from a muted layer. The clip is loaded here, so that a frame never decodes. The sound
    /// is a one-shot of the effects bus and is never stopped by the clip
    template <typename TSink>
    void BindSoundSubTrack(Timeline& timeline, TSink& sink, const ClipSubTrack& subTrack, StringView name, size_t index, float timeScale, ClipBindReport& counts) {
        const StringView target(subTrack.target.data(), subTrack.target.size());
        Optional<String> problem = SoundTargetProblem(target);
        ResourceHandle<AudioClip> clip;
        if (!problem) {
            clip = CoreManager::GetResourceManager().Load<AudioClip>(target);
            if (!clip || clip->GetState() == ResourceState::Failed) {
                problem = String("the sound file cannot be loaded");
            }
        }
        if (problem) {
            ++counts.subSkipped;
            LOG_ERROR("Clip '{}': sub-track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, subTrack.target, *problem);
            return;
        }
        timeline.InsertCallback(subTrack.start * timeScale, [clip = clip.GetPtr(), gate = sink.MakeGate(), volume = subTrack.volume] {
            if (gate()) {
                CoreManager::GetAudio().Play(*clip, AudioBus::Sfx, volume);
            }
        });
        ++counts.sounds;
    }

    /// A tween over 0 to 1 for the stretch `start` to `start + length` of @p subTrack, times @p timeScale, whose setter starts and stops the
    /// emitter at its edges. A tween, not two callbacks: a `yoyo`'s backward leg runs it mirrored, so the stop would come before the start
    template <typename TSink>
    void BindParticleSubTrack(Timeline& timeline, TSink& sink, const SceneNode& root, const ClipSubTrack& subTrack, StringView name, size_t index, float timeScale, ClipBindReport& counts) {
        auto emitter = ResolveParticleTarget(root, StringView(subTrack.target.data(), subTrack.target.size()));
        if (!emitter.has_value()) {
            ++counts.subSkipped;
            LOG_ERROR("Clip '{}': sub-track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, subTrack.target, emitter.error());
            return;
        }
        auto stretch = New<ParticleStretch<decltype(sink.MakeGate())>>(std::move(*emitter), sink.MakeGate());
        const auto setter = [stretch](const float& progress) { stretch->Apply(progress); };
        // A hold before the stretch, as a track has one: a `Seek` back to before it must stop the emitter
        if (subTrack.start > 0.0f) {
            timeline.Insert<float>(0.0f, 0.0f, 0.0f, {.duration = subTrack.start * timeScale}, setter);
        }
        timeline.InsertStretch(subTrack.start * timeScale, subTrack.length * timeScale, setter, [stretch] { stretch->Jumped(); });
        ++counts.particles;
    }

    /// One sub-timeline per sub-track of @p clip, inserted at `start` times @p timeScale and bound through the same @p sink and @p root, so a
    /// nested clip writes through the layer of its parent. A sub-track that cannot be played is one `LOG_ERROR`, `Clip '<name>': sub-track <i>
    /// ('<clip>'): <why>`, and skipped. Adds what the nested clips bound to @p counts
    template <typename TSink>
    void BindSubTracks(Timeline& timeline, TSink& sink, const SceneNode& root, const AnimationClip& clip, StringView name, BindScope& scope, float timeScale, size_t depth, ClipBindReport& counts) {
        for (size_t index = 0; index < clip.subTracks.size(); ++index) {
            const ClipSubTrack& subTrack = clip.subTracks[index];
            if (subTrack.kind == ClipSubTrackKind::Particle) {
                BindParticleSubTrack(timeline, sink, root, subTrack, name, index, timeScale, counts);
                continue;
            }
            if (subTrack.kind == ClipSubTrackKind::Sound) {
                BindSoundSubTrack(timeline, sink, subTrack, name, index, timeScale, counts);
                continue;
            }
            const StringView nestedName(subTrack.clip.data(), subTrack.clip.size());
            auto nested = AdmitNestedClip(scope, subTrack, depth + 1);
            if (!nested.has_value()) {
                ++counts.subSkipped;
                LOG_ERROR("Clip '{}': sub-track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, nestedName, nested.error());
                continue;
            }
            Timeline sub;
            const ClipBindReport inner = BindClip(sub, sink, root, *nested, nestedName, scope, timeScale / subTrack.speed, depth + 1);
            counts.resolved += inner.resolved;
            counts.skipped += inner.skipped;
            counts.events += inner.events;
            counts.nested += 1 + inner.nested;
            counts.particles += inner.particles;
            counts.sounds += inner.sounds;
            counts.subSkipped += inner.subSkipped;
            timeline.Insert(subTrack.start * timeScale, std::move(sub));
        }
    }

    /// Binds every track, event and sub-track of @p clip into @p timeline (one `LOG_ERROR` per track that cannot be, `Clip '<name>': track <i>
    /// ('<path>'): <why>`) and sets the timeline's repeat and yoyo from the clip, and its frame class when @p depth is 0 (a nested clip's run is
    /// a part of its parent's). @p timeScale multiplies every time of the clip (see `AddValueTrack`); @p depth is 0 for the clip a player plays
    template <typename TSink>
    ClipBindReport BindClip(Timeline& timeline, TSink& sink, const SceneNode& root, const AnimationClip& clip, StringView name, BindScope& scope, float timeScale, size_t depth) {
        ClipBindReport counts;
        for (size_t index = 0; index < clip.tracks.size(); ++index) {
            const ClipTrack& track = clip.tracks[index];
            if (track.keys.empty()) {
                ++counts.skipped;
                LOG_ERROR("Clip '{}': track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, track.path, kNoKeyReason);
                continue;
            }
            if (const Optional<String> problem = BindTrack(timeline, sink, root, track, timeScale)) {
                ++counts.skipped;
                LOG_ERROR("Clip '{}': track {} ('{}'): {}", name.empty() ? kUnnamedClip : name, index, track.path, *problem);
            } else {
                ++counts.resolved;
            }
        }
        counts.events = BindEvents(timeline, sink, root, clip, name, timeScale);
        BindSubTracks(timeline, sink, root, clip, name, scope, timeScale, depth, counts);
        if (clip.loop) {
            timeline.RepeatForever();
        } else {
            timeline.Repeat(clip.repeat);
        }
        timeline.Yoyo(clip.yoyo);
        if (depth == 0 && clip.frameClass.has_value()) {
            timeline.SetFrameClass(*clip.frameClass);
        }
        return counts;
    }

}  // namespace BECore::ClipBinding

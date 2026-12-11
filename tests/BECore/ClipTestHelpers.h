#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/ClipTestTypes.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <initializer_list>

namespace BECore::Tests {

    // Builders of the clips of the clip tests. Frame times and key times are powers of two where they are summed, so the numbers are exact.

    inline ClipKey Key(float time, float value, EaseType ease = EaseType::Linear) {
        ClipKey key;
        key.time = time;
        key.value = value;
        key.ease = ease;
        return key;
    }

    inline ClipKey FlagKey(float time, bool on) {
        ClipKey key;
        key.time = time;
        key.on = on;
        return key;
    }

    inline ClipKey TintKey(float time, Color color) {
        ClipKey key;
        key.time = time;
        key.color = color;
        return key;
    }

    inline ClipKey OffsetKey(float time, float x, float y) {
        ClipKey key;
        key.time = time;
        key.value = x;
        key.valueY = y;
        return key;
    }

    inline ClipEventKey EventKey(StringView name, float time, float value = 0.0f) {
        ClipEventKey event;
        event.name = String(name);
        event.time = time;
        event.value = value;
        return event;
    }

    inline ClipSubTrack SubTrack(StringView clip, float start = 0.0f, float speed = 1.0f) {
        ClipSubTrack subTrack;
        subTrack.clip = String(clip);
        subTrack.start = start;
        subTrack.speed = speed;
        return subTrack;
    }

    inline ClipSubTrack ParticleSubTrack(StringView target, float start, float length) {
        ClipSubTrack subTrack;
        subTrack.kind = ClipSubTrackKind::Particle;
        subTrack.target = String(target);
        subTrack.start = start;
        subTrack.length = length;
        return subTrack;
    }

    inline ClipSubTrack SoundSubTrack(StringView target, float start, float volume = 1.0f) {
        ClipSubTrack subTrack;
        subTrack.kind = ClipSubTrackKind::Sound;
        subTrack.target = String(target);
        subTrack.start = start;
        subTrack.volume = volume;
        return subTrack;
    }

    inline ClipTrack Track(StringView path, ClipTrackKind kind, std::initializer_list<ClipKey> keys) {
        ClipTrack track;
        track.path = String(path);
        track.kind = kind;
        track.keys = Vector<ClipKey>(keys);
        return track;
    }

    inline ClipTrack FloatTrack(StringView path, std::initializer_list<ClipKey> keys) {
        return Track(path, ClipTrackKind::Float, keys);
    }

    inline AnimationClip ClipOf(std::initializer_list<ClipTrack> tracks) {
        AnimationClip clip;
        clip.tracks = Vector<ClipTrack>(tracks);
        return clip;
    }

    /// A track that cannot be bound over a node with a `ClipProbe` and a `ClipUnlisted` on it, and a part of the reason that names why
    struct RefusedTrackCase {
        const char* path;
        ClipTrackKind kind;
        const char* reason;
    };

    inline Vector<RefusedTrackCase> RefusedTrackCases() {
        return {
            {"nonsense", ClipTrackKind::Float, "the path must be"},
            {"child/ghost/component/ClipProbe/speed", ClipTrackKind::Float, "there is no child 'ghost'"},
            {"component/ClipProbeOther/speed", ClipTrackKind::Float, "the node has no component 'ClipProbeOther'"},
            {"component/ClipUnlisted/speed", ClipTrackKind::Float, "the type 'ClipUnlisted' is not registered"},
            {"component/ClipProbe/ghost", ClipTrackKind::Float, "ghost"},
            {"component/ClipProbe/list[0]", ClipTrackKind::Float, "not fixed"},
            {"component/ClipProbe/count", ClipTrackKind::Float, "not of the type"},
            {"component/ClipProbe/speed", ClipTrackKind::Bool, "not of the type"},
            {"component/ClipProbe/locked", ClipTrackKind::Float, "readonly"},
            {"component/ClipProbe/secret", ClipTrackKind::Float, "hidden"},
        };
    }

    /// A component that no registry holds: it answers `GetTypeMeta()` as a type of the engine does, and the generator never saw it
    class ClipUnlisted : public IComponent {
    public:
        static const ClassMeta& Meta() {
            static constexpr ClassMeta kMeta{StringUtils::GetHash("ClipUnlisted"), "ClipUnlisted"};
            return kMeta;
        }

        const ClassMeta& GetTypeMeta() const override {
            return Meta();
        }

        bool HasOnDraw() const override {
            return false;
        }
    };

}  // namespace BECore::Tests

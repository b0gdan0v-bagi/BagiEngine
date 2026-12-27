#include <BECore/Clips/AnimationClip.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Fuzz/FuzzSeeds.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kClipFolder = "clip";
        constexpr const char* kSceneFolder = "scene";

        /// A speed above `ClipLimits::kMaxSubTrackSpeed`
        constexpr float kTooFast = 500.0f;

        /// A node file whose component carries the clip itself: `FuzzSceneNode` reaches it by the reflection reader, which does not limit it
        constexpr StringView kClipNodeFile = R"(<node name="Badge"><components>
  <component type="TransformComponent"/>
  <component type="AnimationPlayerComponent" playOnStart="false" speed="1.5">
    <clip repeat="2" yoyo="true">
      <tracks>
        <track path="component/TransformComponent/scaleX" kind="Float">
          <keys><key time="0" value="1"/><key time="0.5" ease="QuadOut" value="2"/></keys>
        </track>
      </tracks>
      <events><event name="Hit" time="0.25" value="3"/></events>
      <subTracks>
        <subTrack kind="Clip" clip="Sparkle" start="0.1" speed="2"/>
        <subTrack kind="Particle" target="child/Sparks" start="0.2" length="0.5"/>
        <subTrack kind="Sound" target="sounds/Blip.wav" start="0.3" volume="0.5"/>
      </subTracks>
    </clip>
  </component>
</components></node>)";

        ClipKey KeyAt(float time, EaseType ease, float value) {
            ClipKey key;
            key.time = time;
            key.ease = ease;
            key.value = value;
            return key;
        }

        ClipEventKey EventAt(StringView name, float time, float value) {
            ClipEventKey event;
            event.name = String(name);
            event.time = time;
            event.value = value;
            return event;
        }

        ClipTrack TrackOf(StringView path, ClipTrackKind kind, Vector<ClipKey> keys) {
            ClipTrack track;
            track.path = String(path);
            track.kind = kind;
            track.keys = std::move(keys);
            return track;
        }

        ClipSubTrack SubTrackOf(ClipSubTrackKind kind, StringView target, float start) {
            ClipSubTrack subTrack;
            subTrack.kind = kind;
            subTrack.start = start;
            if (kind == ClipSubTrackKind::Clip) {
                subTrack.clip = String(target);
            } else {
                subTrack.target = String(target);
            }
            return subTrack;
        }

        /// One track of every kind, with a few easings
        AnimationClip AllTrackKinds() {
            AnimationClip clip;
            ClipKey tint = KeyAt(1.0f, EaseType::SineInOut, 0.0f);
            tint.color = Color{0, 0, 255, 128};
            ClipKey flip = KeyAt(0.5f, EaseType::Linear, 0.0f);
            flip.on = true;
            ClipKey side = KeyAt(1.0f, EaseType::Linear, 40.0f);
            side.valueY = -3.0f;
            clip.tracks.push_back(
                TrackOf("component/TransformComponent/x", ClipTrackKind::Float, {KeyAt(0.0f, EaseType::Linear, 0.0f), KeyAt(0.5f, EaseType::QuadOut, 120.0f), KeyAt(1.0f, EaseType::Linear, 40.0f)}));
            clip.tracks.push_back(TrackOf("child/Label/component/SpriteRendererComponent/flipX", ClipTrackKind::Bool, {KeyAt(0.0f, EaseType::Linear, 0.0f), flip}));
            clip.tracks.push_back(TrackOf("component/QuadRendererComponent/color", ClipTrackKind::Color, {KeyAt(0.0f, EaseType::Linear, 0.0f), tint}));
            clip.tracks.push_back(TrackOf("component/TransformComponent/position", ClipTrackKind::Vec2, {KeyAt(0.0f, EaseType::Linear, 0.0f), side}));
            ClipKey turned = KeyAt(1.0f, EaseType::Linear, -30.0f);
            turned.valueY = 370.0f;
            turned.valueZ = 90.0f;
            clip.tracks.push_back(TrackOf("component/TransformComponent/rotation", ClipTrackKind::Rotation, {KeyAt(0.0f, EaseType::Linear, 0.0f), turned}));
            return clip;
        }

        /// A track, two events and a sub-track of each kind
        AnimationClip WithEventsAndSubTracks() {
            AnimationClip clip;
            clip.tracks.push_back(TrackOf("component/TransformComponent/scaleX", ClipTrackKind::Float, {KeyAt(0.0f, EaseType::Linear, 1.0f), KeyAt(0.25f, EaseType::BackOut, 2.0f)}));
            clip.events.push_back(EventAt("Hit", 0.5f, 3.0f));
            clip.events.push_back(EventAt("Done", 1.0f, 0.0f));
            clip.subTracks.push_back(SubTrackOf(ClipSubTrackKind::Clip, "Sparkle", 0.25f));
            ClipSubTrack spark = SubTrackOf(ClipSubTrackKind::Particle, "child/Sparks", 0.5f);
            spark.length = 1.0f;
            clip.subTracks.push_back(spark);
            ClipSubTrack blip = SubTrackOf(ClipSubTrackKind::Sound, "sounds/Blip.wav", 0.25f);
            blip.volume = 0.8f;
            clip.subTracks.push_back(blip);
            return clip;
        }

        AnimationClip Looping(bool yoyo) {
            AnimationClip clip = AllTrackKinds();
            clip.tracks.resize(1);
            if (yoyo) {
                clip.repeat = 3;
                clip.yoyo = true;
                clip.frameClass = AnimationFrameClass::Interactive;
            } else {
                clip.loop = true;
            }
            return clip;
        }

        /// Two keys at one time, which is a step, and a key that is not in order
        AnimationClip StepKeys() {
            AnimationClip clip;
            clip.tracks.push_back(
                TrackOf("component/TransformComponent/x", ClipTrackKind::Float, {KeyAt(0.5f, EaseType::Linear, 3.0f), KeyAt(0.5f, EaseType::Linear, 9.0f), KeyAt(0.0f, EaseType::Linear, 1.0f)}));
            return clip;
        }

        /// The XML of a clip file: what the writer makes, under the document element a config of a game has
        String TextOf(const AnimationClip& clip) {
            XmlSerializer writer;
            clip.Serialize(writer);
            String text = writer.SaveToString();
            constexpr StringView kWriterRoot = "root";
            constexpr StringView kDocumentElement = "Clip";
            for (const StringView tag : {StringView("<root"), StringView("</root>")}) {
                const size_t at = text.rfind(tag.data(), String::npos, tag.size());
                FUZZ_CHECK(at != String::npos);
                text.replace(at + (tag[1] == '/' ? 2 : 1), kWriterRoot.size(), kDocumentElement.data(), kDocumentElement.size());
            }
            return text;
        }

        FuzzBytes CookedBytes(const AnimationClip& clip) {
            BinarySerializer writer;
            FUZZ_CHECK(WriteContentStamp(writer, AnimationClip::GetStaticTypeName()));
            clip.Serialize(writer);
            const Vector<uint8_t>& data = writer.GetData();
            return FuzzBytes(data.begin(), data.end());
        }

        /// @p text with the first @p from replaced by @p to: a file with one fault of the text that a writer would not make
        FuzzBytes Edited(const String& text, StringView from, StringView to) {
            String edited = text;
            const size_t at = edited.find(from.data(), 0, from.size());
            FUZZ_CHECK(at != String::npos);
            edited.replace(at, from.size(), to.data(), to.size());
            return TextBytes(edited);
        }

        void AddFaultSeeds(Vector<FuzzSeedFile>& seeds) {
            const String written = TextOf(WithEventsAndSubTracks());
            seeds.push_back({kClipFolder, "fault-bad-enum.xml", Edited(written, "kind=\"Particle\"", "kind=\"Wobble\"")});
            seeds.push_back({kClipFolder, "fault-unknown-key.xml", Edited(written, "<item name=\"Hit\"", "<item bogus=\"1\" name=\"Hit\"")});
            seeds.push_back({kClipFolder, "fault-bad-number.xml", Edited(written, "length=\"1\"", "length=\"1x\"")});

            AnimationClip flat = WithEventsAndSubTracks();
            flat.subTracks[1].length = 0.0f;
            seeds.push_back({kClipFolder, "fault-particle-length.xml", TextBytes(TextOf(flat))});

            AnimationClip silent = WithEventsAndSubTracks();
            silent.subTracks[2].target.clear();
            seeds.push_back({kClipFolder, "fault-sound-target.xml", TextBytes(TextOf(silent))});

            AnimationClip fast = WithEventsAndSubTracks();
            fast.subTracks[0].speed = kTooFast;
            seeds.push_back({kClipFolder, "fault-speed.xml", TextBytes(TextOf(fast))});

            AnimationClip empty = AllTrackKinds();
            empty.tracks[0].keys.clear();
            seeds.push_back({kClipFolder, "fault-track-without-key.xml", TextBytes(TextOf(empty))});

            AnimationClip nameless = WithEventsAndSubTracks();
            nameless.events[0].name.clear();
            seeds.push_back({kClipFolder, "fault-event-name.xml", TextBytes(TextOf(nameless))});
        }

    }  // namespace

    void AddClipSeeds(Vector<FuzzSeedFile>& seeds) {
        seeds.push_back({kClipFolder, "all-track-kinds.xml", TextBytes(TextOf(AllTrackKinds()))});
        seeds.push_back({kClipFolder, "events-and-sub-tracks.xml", TextBytes(TextOf(WithEventsAndSubTracks()))});
        seeds.push_back({kClipFolder, "loop.xml", TextBytes(TextOf(Looping(false)))});
        seeds.push_back({kClipFolder, "yoyo.xml", TextBytes(TextOf(Looping(true)))});
        seeds.push_back({kClipFolder, "step-keys.xml", TextBytes(TextOf(StepKeys()))});
        seeds.push_back({kClipFolder, "cooked.bin", CookedBytes(WithEventsAndSubTracks())});
        AddFaultSeeds(seeds);
        seeds.push_back({kSceneFolder, "node-file-animation-clip.xml", TextBytes(kClipNodeFile)});
    }

}  // namespace BECore::Fuzz

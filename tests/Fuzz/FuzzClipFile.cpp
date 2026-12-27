#include <BECore/Animation/TweenManager.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/Clips/ClipLibrary.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinaryFormat.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>
#include <cstring>

namespace BECore::Fuzz {

    namespace {

        constexpr StringView kDocumentName = "FuzzClip";
        constexpr float kFrameSeconds = 1.0f / 60.0f;

        /// What `CheckClip` is asked against: a node with a transform and a rect, a child with an emitter that a clip may start, a child with a sprite
        constexpr const char* kTree = R"(<SceneManager><scenes><scene type="Scene" name="Fuzz"><nodes>
  <node name="Root"><components>
    <component type="TransformComponent" x="1" y="2"/>
    <component type="RectComponent" width="3" height="4"/>
  </components><children>
    <node name="Sparks"><components><component type="ParticleEmitterComponent" playOnStart="false"/></components></node>
    <node name="Label"><components><component type="TransformComponent"/></components></node>
  </children></node>
</nodes></scene></scenes></SceneManager>)";

        using ReadResult = std::expected<AnimationClip, Vector<String>>;

        bool StartsWithMagic(const uint8_t* data, size_t size) {
            return size >= sizeof(BinaryFormat::Magic) && std::memcmp(data, BinaryFormat::Magic, sizeof(BinaryFormat::Magic)) == 0;
        }

        ReadResult Refuse(StringView what) {
            return std::unexpected(Vector<String>{Format("Clip '{}': {}", kDocumentName, what)});
        }

        /// The reader of a clip file as `ReadClipConfig` has it, over the bytes: a cooked document when it starts with the magic, else XML text
        ReadResult Read(const uint8_t* data, size_t size) {
            if (StartsWithMagic(data, size)) {
                BinaryDeserializer reader;
                if (!reader.LoadFromBuffer(data, size)) {
                    return Refuse("the cooked document does not load");
                }
                return ReadCookedClip(reader, kDocumentName);
            }
            // A buffer of its own: pugixml reads a text that looks like UTF-16 or UTF-32 as words
            const String text(reinterpret_cast<const char*>(data), size);
            XmlDeserializer reader;
            if (!reader.LoadFromString(text)) {
                return Refuse("the text is not XML");
            }
            return ReadClip(reader, kDocumentName);
        }

        String Joined(const Vector<String>& messages) {
            String text;
            for (const String& message : messages) {
                text += message;
                text += '\n';
            }
            return text;
        }

        bool IsWithin(float value, float low, float high) {
            return std::isfinite(value) && value >= low && value <= high;
        }

        template <typename TEnum>
        bool IsKnown(TEnum value) {
            return !EnumUtils<TEnum>::ToString(value).empty();
        }

        void CheckMessages(const Vector<String>& messages) {
            FUZZ_CHECK(!messages.empty());
            const String prefix = Format("Clip '{}'", kDocumentName);
            for (const String& message : messages) {
                FUZZ_CHECK(!message.empty() && message.size() <= ClipLimits::kMaxProblemBytes);
                FUZZ_CHECK(!HasControlCharacter(StringView(message)));
                FUZZ_CHECK(StringView(message).starts_with(prefix));
            }
        }

        /// What an accepted clip is: inside every `ClipLimits`, which `Sanitize` and the loader's refusals guarantee between them
        void CheckLimits(const AnimationClip& clip) {
            using namespace ClipLimits;
            FUZZ_CHECK(clip.tracks.size() <= kMaxTracks);
            for (const ClipTrack& track : clip.tracks) {
                FUZZ_CHECK(track.path.size() <= kMaxPathBytes);
                FUZZ_CHECK(IsKnown(track.kind));
                FUZZ_CHECK(!track.keys.empty() && track.keys.size() <= kMaxKeysPerTrack);
                float previous = 0.0f;
                for (const ClipKey& key : track.keys) {
                    FUZZ_CHECK(IsWithin(key.time, 0.0f, kMaxTime));
                    FUZZ_CHECK(key.time >= previous);
                    previous = key.time;
                    FUZZ_CHECK(IsKnown(key.ease));
                    FUZZ_CHECK(IsWithin(key.value, -kMaxValue, kMaxValue));
                    FUZZ_CHECK(IsWithin(key.valueY, -kMaxValue, kMaxValue));
                    FUZZ_CHECK(IsWithin(key.valueZ, -kMaxValue, kMaxValue));
                }
            }
            FUZZ_CHECK(clip.events.size() <= kMaxEvents);
            float previousEvent = 0.0f;
            for (const ClipEventKey& event : clip.events) {
                FUZZ_CHECK(!event.name.empty() && event.name.size() <= kMaxEventNameBytes);
                FUZZ_CHECK(IsWithin(event.time, 0.0f, kMaxTime));
                FUZZ_CHECK(event.time >= previousEvent);
                previousEvent = event.time;
                FUZZ_CHECK(IsWithin(event.value, -kMaxValue, kMaxValue));
            }
            FUZZ_CHECK(clip.subTracks.size() <= kMaxSubTracks);
            for (const ClipSubTrack& subTrack : clip.subTracks) {
                FUZZ_CHECK(IsKnown(subTrack.kind));
                FUZZ_CHECK(IsWithin(subTrack.start, 0.0f, kMaxTime));
                FUZZ_CHECK(subTrack.target.size() <= kMaxTargetBytes);
                FUZZ_CHECK(IsWithin(subTrack.length, 0.0f, kMaxTime));
                FUZZ_CHECK(IsWithin(subTrack.volume, 0.0f, 1.0f));
                switch (subTrack.kind) {
                    case ClipSubTrackKind::Clip:
                        FUZZ_CHECK(!subTrack.clip.empty() && subTrack.clip.size() <= kMaxClipNameBytes);
                        FUZZ_CHECK(IsValidSubTrackSpeed(subTrack.speed));
                        break;
                    case ClipSubTrackKind::Particle:
                        FUZZ_CHECK(subTrack.length > 0.0f);
                        break;
                    case ClipSubTrackKind::Sound:
                        FUZZ_CHECK(!subTrack.target.empty());
                        break;
                }
            }
            FUZZ_CHECK(clip.repeat >= 1 && clip.repeat <= kMaxRepeat);
            FUZZ_CHECK(!clip.frameClass.has_value() || IsKnown(*clip.frameClass));
        }

        Vector<uint8_t> BytesOf(const AnimationClip& clip) {
            BinarySerializer writer;
            clip.Serialize(writer);
            return writer.GetData();
        }

        String TextOf(const AnimationClip& clip) {
            XmlSerializer writer;
            clip.Serialize(writer);
            return writer.SaveToString();
        }

        /// The length of one run, which a particle stretch makes longer than any time of the file
        void CheckDuration(const AnimationClip& clip) {
            float longestLength = 0.0f;
            for (const ClipSubTrack& subTrack : clip.subTracks) {
                longestLength = std::max(longestLength, subTrack.length);
            }
            const float duration = clip.Duration();
            FUZZ_CHECK(IsWithin(duration, 0.0f, ClipLimits::kMaxTime + longestLength));
        }

        /// Whether a name of the clip has a NUL inside: a cooked document may hold one, a text (a C string in the XML writer) cannot
        bool HasEmbeddedNul(const AnimationClip& clip) {
            const auto nul = [](const String& text) { return text.find('\0') != String::npos; };
            for (const ClipTrack& track : clip.tracks) {
                if (nul(track.path)) {
                    return true;
                }
            }
            for (const ClipEventKey& event : clip.events) {
                if (nul(event.name)) {
                    return true;
                }
            }
            for (const ClipSubTrack& subTrack : clip.subTracks) {
                if (nul(subTrack.clip) || nul(subTrack.target)) {
                    return true;
                }
            }
            return false;
        }

        /// The clip written by `XmlSerializer` reads again with no message, equal, and writes the same text; written as a cooked document it reads again equal
        void CheckRoundTrip(const AnimationClip& clip) {
            if (!HasEmbeddedNul(clip)) {
                const String written = TextOf(clip);
                const ReadResult again = Read(reinterpret_cast<const uint8_t*>(written.data()), written.size());
                FUZZ_CHECK(again.has_value());
                FUZZ_CHECK(BytesOf(*again) == BytesOf(clip));
                FUZZ_CHECK(TextOf(*again) == written);
            }
            BinarySerializer cooked;
            FUZZ_CHECK(WriteContentStamp(cooked, AnimationClip::GetStaticTypeName()));
            clip.Serialize(cooked);
            const Vector<uint8_t>& bytes = cooked.GetData();
            const ReadResult again = Read(bytes.data(), bytes.size());
            FUZZ_CHECK(again.has_value());
            FUZZ_CHECK(BytesOf(*again) == BytesOf(clip));
        }

        /// A sound is looked for in `CoreManager`'s file system, which a target does not have: `CheckClip` is asked about the rest
        AnimationClip WithoutSounds(const AnimationClip& clip) {
            AnimationClip copy = clip;
            copy.subTracks.clear();
            for (const ClipSubTrack& subTrack : clip.subTracks) {
                if (subTrack.kind != ClipSubTrackKind::Sound) {
                    copy.subTracks.push_back(subTrack);
                }
            }
            return copy;
        }

        /// The play of `AnimationPlayerComponent`, stepped by a frame, a second and the longest clip: however short a loop or a repeat is, a step returns
        void PlayAFewSteps(SceneNode& root, const AnimationClip& clip, const ConfigManager& configs) {
            TweenManager tweens;
            const IntrusivePtr<TweenHandle> handle = PlayClip(tweens, root, clip, {.name = kDocumentName, .configs = &configs});
            for (const float step : {kFrameSeconds, 1.0f, ClipLimits::kMaxTime}) {
                tweens.Advance(step);
            }
            tweens.Clear();
        }

        /// `CheckClip`, then a play, over a tree and an empty config manager of this call (the game's is never asked): every fault has a reason of bounded size and the count is bounded
        void CheckAgainstATree(const AnimationClip& clip) {
            XmlDeserializer reader;
            FUZZ_CHECK(reader.LoadFromString(kTree));
            const IntrusivePtr<SceneManager> manager = New<SceneManager>();
            manager->Deserialize(reader);
            manager->Initialize();
            Scene* scene = manager->GetActiveScene();
            FUZZ_CHECK(scene != nullptr && !scene->GetRootNode().GetChildren().empty());
            SceneNode& root = *scene->GetRootNode().GetChildren()[0];

            const FileSystem files;
            ConfigManager configs(files);
            configs.Initialize();
            const AnimationClip silent = WithoutSounds(clip);
            const Vector<ClipTrackFault> faults = CheckClip(root, silent, &configs);
            FUZZ_CHECK(faults.size() <= ClipLimits::kMaxTracks + ClipLimits::kMaxSubTracks);
            for (const ClipTrackFault& fault : faults) {
                // A reason names the child or the type of the path, text of the file as the path is; PlayClip's log line has the whole path in it as well
                FUZZ_CHECK(!fault.reason.empty() && fault.reason.size() <= ClipLimits::kMaxPathBytes + kMaxRefusalBytes);
                FUZZ_CHECK((fault.track == ClipTrackFault::kNone) != (fault.subTrack == ClipTrackFault::kNone));
            }
            PlayAFewSteps(root, silent, configs);
        }

    }  // namespace

    void FuzzClipFile(const uint8_t* data, size_t size) {
        const ReadResult first = Read(data, size);
        const ReadResult second = Read(data, size);
        FUZZ_CHECK(first.has_value() == second.has_value());
        if (!first.has_value()) {
            CheckMessages(first.error());
            FUZZ_CHECK(Joined(first.error()) == Joined(second.error()));
            return;
        }
        FUZZ_CHECK(BytesOf(*first) == BytesOf(*second));

        CheckLimits(*first);
        FUZZ_CHECK(BytesOf(first->Sanitized()) == BytesOf(*first));
        CheckDuration(*first);
        CheckRoundTrip(*first);
        CheckAgainstATree(*first);
    }

}  // namespace BECore::Fuzz

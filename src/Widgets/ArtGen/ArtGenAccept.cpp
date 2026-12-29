#include "ArtGenAccept.h"

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/ArtGen/ArtGenAtlasAccept.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>

namespace BECore {

    namespace {

        // How many of the sprites that draw a file a refusal names before it counts the rest
        constexpr size_t kNamedSharers = 3;
        constexpr Array<uint8_t, 8> kPngSignature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        // The signature, the IHDR length and type, then width and height as big-endian 32-bit numbers
        constexpr size_t kPngHeaderBytes = 24;
        constexpr size_t kPngWidthOffset = 16;
        constexpr StringView kPngExtension = ".png";
        constexpr StringView kProvenanceExtension = ".artgen.json";

        uint32_t ReadBigEndian32(const uint8_t* bytes) {
            return (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16) | (static_cast<uint32_t>(bytes[2]) << 8) | static_cast<uint32_t>(bytes[3]);
        }

        std::expected<void, String> CopyOver(const Path& from, const Path& to) {
            if (const auto copied = CopyFileTo(from, to, CopyMode::Overwrite); !copied) {
                return std::unexpected(Format("cannot copy '{}' to '{}': {}", from.View(), to.View(), copied.error()));
            }
            return {};
        }

        /// The record of an older editor, named by the stem alone, so media files of one stem shared it
        Path LegacyProvenanceFileOf(const Path& mediaFile) {
            return mediaFile.ReplaceExtension(kProvenanceExtension);
        }

        /// The record an image or a sound accept merges into: a variant may have no provenance file, but one that is there has to read
        std::expected<JsonMemberMap, String> LoadRecordIfThere(const Path& provenance) {
            if (provenance.Empty() || !GetFileInfo(provenance)) {
                return JsonMemberMap();
            }
            return LoadArtGenProvenance(provenance);
        }

        /// What the generation put into @p record, as one text
        String GenerationText(JsonMemberMap record) {
            record.Erase("accepted");
            record.Erase("kept");
            String text;
            JsonWriter writer(text);
            record.Write(writer);
            return text;
        }

        constexpr StringView kWavExtension = ".wav";
        constexpr StringView kAssetsPrefix = "assets/";
        constexpr int kProvenanceIndent = 2;

        PoolString PackedSourceOf(const SpriteEntry& entry) {
            return entry.atlas && entry.atlas->source ? entry.atlas->source->texturePath : PoolString{};
        }

        /// The file in the folder of accepts that the sprite @p sprite has under its name, in other letters or the same; empty when it has none
        PoolString OwnPictureOf(const SpriteEntry& sprite, StringView named) {
            const StringView folder = named.substr(0, named.rfind('/') + 1);
            for (const PoolString held : {PackedSourceOf(sprite), sprite.texturePath}) {
                const StringView path = held.ToStringView();
                if (path.starts_with(folder) && path.ends_with(kPngExtension) && AsciiText::EqualsIgnoreCase(path, named)) {
                    return held;
                }
            }
            return PoolString{};
        }

        /// The refusal of a write over @p path naming the sprites other than @p sprite that draw it; nothing when there is none
        std::expected<void, String> CheckOtherSprites(const TextureLibrary& library, StringView sprite, StringView path) {
            String names;
            size_t count = 0;
            for (const SpriteEntry& entry : library.GetAll()) {
                if (entry.name.ToStringView() == sprite || !SpriteDrawsFile(entry, path)) {
                    continue;
                }
                if (count < kNamedSharers) {
                    AppendFormat(names, "{}'{}'", count == 0 ? "" : ", ", entry.name.ToStringView());
                }
                ++count;
            }
            if (count == 0) {
                return {};
            }
            if (count > kNamedSharers) {
                AppendFormat(names, " and {} more", count - kNamedSharers);
            }
            return std::unexpected(Format("{} {} {}, which Accept would write over: accept under another name", names, count == 1 ? "draws" : "draw", path));
        }

        /// The extension of the game's file of a kind of art; none for a text that is not a kind
        Optional<StringView> GameExtensionOf(StringView kind) {
            if (kind == kKindImage) {
                return kPngExtension;
            }
            if (kind == kKindAudio) {
                return kWavExtension;
            }
            if (kind == kKindModel) {
                return kArtGenModelExtension;
            }
            return std::nullopt;
        }

        /// Whether the file name of the path at `accepted.<key>` is @p name, ASCII case ignored
        bool AcceptedNames(JsonView accepted, StringView key, StringView name) {
            const Optional<String> path = GetParamString(accepted, key);
            return path && AsciiText::EqualsIgnoreCase(PathFilename(StringView(*path)), name);
        }

        /// Whether the legacy record @p record is the one of @p media: what its `accepted` names, or with none its `kind`. One that is not there
        /// or does not read is nobody's
        bool IsLegacyRecordOf(const Path& record, const Path& media) {
            const auto text = ReadTextFile(record);
            if (!text) {
                return false;
            }
            JsonTape tape;
            if (!tape.Parse(WithoutUtf8Bom(StringView(text->data(), text->size()))) || !JsonView(tape, 0).IsObject()) {
                return false;
            }
            const JsonView root(tape, 0);
            const StringView extension = PathExtension(media.View());
            if (const Optional<JsonView> accepted = FindParam(root, "accepted")) {
                if (AsciiText::EqualsIgnoreCase(extension, kPngExtension)) {
                    const Optional<String> sprite = GetParamString(*accepted, "sprite");
                    return sprite && AsciiText::EqualsIgnoreCase(StringView(*sprite), PathStem(media.View()));
                }
                const StringView name = PathFilename(media.View());
                if (AsciiText::EqualsIgnoreCase(extension, kWavExtension)) {
                    return AcceptedNames(*accepted, "clip", name);
                }
                return AsciiText::EqualsIgnoreCase(extension, kArtGenModelExtension) && AcceptedNames(*accepted, "model", name);
            }
            const Optional<String> kind = GetParamString(root, "kind");
            const Optional<StringView> ofKind = GameExtensionOf(kind ? StringView(*kind) : StringView(kKindImage));
            return ofKind && AsciiText::EqualsIgnoreCase(*ofKind, extension);
        }

        /// Removes @p record; a file that is not there is no error
        std::expected<void, String> RemoveRecord(const Path& record) {
            if (!GetFileInfo(record)) {
                return {};
            }
            if (const auto removed = RemoveFile(record); !removed) {
                return std::unexpected(Format("cannot remove the old '{}': {}", record.View(), removed.error()));
            }
            return {};
        }

        /// The app's file of @p name under @p assetsDir, in the spelling the folder holds it: a sprite renamed in case only keeps the file it has
        Path AppMediaFile(const Path& assetsDir, StringView name, StringView extension) {
            Path file = assetsDir / kArtGenAssetsFolder / Format("{}{}", name, extension);
            if (const Optional<String> other = FindFileOfOtherCase(file)) {
                return file.Parent() / StringView(*other);
            }
            return file;
        }

        /// The `seed` of the record when it is an integer that fits 64 bits
        Optional<int64_t> SeedOf(const JsonMemberMap& record) {
            const String* text = record.Find("seed");
            JsonTape tape;
            if (text == nullptr || !tape.Parse(StringView(text->data(), text->size()))) {
                return std::nullopt;
            }
            return JsonView(tape, 0).AsInt64();
        }

        bool IsClipPart(StringView part) {
            if (part.empty() || part == "." || part == "..") {
                return false;
            }
            return std::all_of(part.begin(), part.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; });
        }

        void ReloadSourcesUnder(SceneNode& node, PoolString clip, uint32_t& count) {
            if (auto source = node.GetComponent<AudioSourceComponent>()) {
                if (source->_clip == clip) {
                    source->ReloadClip();
                    ++count;
                }
            }
            for (const auto& child : node.GetChildren()) {
                ReloadSourcesUnder(*child, clip, count);
            }
        }

        bool IsSameRect(const Rect& a, const Rect& b) {
            return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
        }

        bool IsSamePackRecord(const Optional<AtlasPackRecord>& a, const Optional<AtlasPackRecord>& b) {
            if (a.has_value() != b.has_value()) {
                return false;
            }
            return !a.has_value() || (a->padding == b->padding && a->sizeMode == b->sizeMode && a->maxSide == b->maxSide);
        }

        bool IsSameAtlasLink(const Optional<SpriteAtlasLink>& a, const Optional<SpriteAtlasLink>& b) {
            if (a.has_value() != b.has_value()) {
                return false;
            }
            if (!a.has_value()) {
                return true;
            }
            if (a->name != b->name || a->source.has_value() != b->source.has_value() || !IsSamePackRecord(a->pack, b->pack)) {
                return false;
            }
            return !a->source.has_value() || (a->source->texturePath == b->source->texturePath && IsSameRect(a->source->rect, b->source->rect));
        }

        void ReloadUnder(SceneNode& node, PoolString sprite, PoolString texturePath, uint32_t& count) {
            if (auto renderer = node.GetComponent<SpriteRendererComponent>()) {
                if ((!sprite.Empty() && renderer->_spriteId == sprite) || (!texturePath.Empty() && renderer->_texturePath == texturePath)) {
                    renderer->ReloadTexture();
                    ++count;
                }
            }
            for (const auto& child : node.GetChildren()) {
                ReloadUnder(*child, sprite, texturePath, count);
            }
        }

    }  // namespace

    std::expected<void, String> CheckFileCase(const Path& media, const Path& record) {
        for (const Path* const file : {&media, &record}) {
            if (const Optional<String> other = FindFileOfOtherCase(*file)) {
                return std::unexpected(OtherCaseError(PathFilename(file->View()), *other));
            }
        }
        return {};
    }

    std::expected<void, String> WriteArtGenProvenance(const Path& file, const JsonMemberMap& record) {
        String text;
        JsonWriter writer(text, kProvenanceIndent);
        record.Write(writer);
        text.push_back('\n');
        return WriteFileAtomically(file, text);
    }

    std::expected<JsonMemberMap, String> LoadArtGenProvenance(const Path& file) {
        JsonMemberMap record;
        if (file.Empty()) {
            return record;
        }
        const auto text = ReadTextFile(file);
        if (!text) {
            return std::unexpected(Format("cannot read '{}': {}", file.View(), text.error()));
        }
        JsonTape tape;
        if (!tape.Parse(WithoutUtf8Bom(StringView(text->data(), text->size()))) || !JsonView(tape, 0).IsObject()) {
            return std::unexpected(Format("'{}' is not a JSON object", file.View()));
        }
        record.Assign(JsonView(tape, 0), {});
        return record;
    }

    JsonMemberMap ReadArtGenProvenance(const Path& file) {
        return LoadArtGenProvenance(file).value_or(JsonMemberMap());
    }

    Optional<bool> IsSameArtGenGeneration(const Path& appRecord, const Path& variantRecord) {
        if (appRecord.Empty() || variantRecord.Empty()) {
            return std::nullopt;
        }
        auto app = LoadArtGenProvenance(appRecord);
        auto variant = LoadArtGenProvenance(variantRecord);
        if (!app || !variant) {
            return std::nullopt;
        }
        return GenerationText(std::move(*app)) == GenerationText(std::move(*variant));
    }

    void WriteArtGenStep(IComponent& component, StringView label, FunctionRef<void()> write) {
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene == nullptr) {
            write();
            return;
        }
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        SceneEditCapture capture;
        IComponent* const edited[] = {&component};
        history.BeginEdit(*scene, capture, edited);
        write();
        history.CommitEdit(*scene, capture, label);
    }

    bool IsSameSpriteEntry(const SpriteEntry& a, const SpriteEntry& b) {
        return a.name == b.name && a.texturePath == b.texturePath && IsSameRect(a.srcRect, b.srcRect) && IsSameAtlasLink(a.atlas, b.atlas);
    }

    String ArtGenGameFile(StringView name, StringView kind) {
        return Format("assets/{}/{}{}", kArtGenAssetsFolder, name, GameExtensionOf(kind).value_or(kPngExtension));
    }

    bool SpriteDrawsFile(const SpriteEntry& entry, StringView texturePath) {
        return AsciiText::EqualsIgnoreCase(entry.texturePath.ToStringView(), texturePath) || AsciiText::EqualsIgnoreCase(PackedSourceOf(entry).ToStringView(), texturePath);
    }

    std::expected<String, String> ArtGenPictureFile(const TextureLibrary& library, StringView sprite) {
        String path = ArtGenGameFile(sprite, kKindImage);
        // Find, not Intern: the replace notice asks for a half-typed name
        const Optional<PoolString> id = PoolString::Find(sprite);
        if (const SpriteEntry* const own = id ? library.GetSprite(*id) : nullptr) {
            if (const PoolString held = OwnPictureOf(*own, StringView(path)); !held.Empty()) {
                path = String(held.ToStringView());
            }
        }
        if (auto spelled = CheckNewSpritePicture(library, sprite, StringView(path)); !spelled) {
            return std::unexpected(spelled.error());
        }
        if (auto alone = CheckOtherSprites(library, sprite, StringView(path)); !alone) {
            return std::unexpected(alone.error());
        }
        return path;
    }

    bool IsValidSpriteName(StringView name) {
        if (name.empty() || name.size() > kMaxSpriteNameLength) {
            return false;
        }
        for (const char c : name) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (!ok) {
                return false;
            }
        }
        return true;
    }

    Optional<Pair<uint32_t, uint32_t>> ReadPngSize(const Path& file) {
        auto stream = File::Open(file, FileMode::Read);
        if (!stream) {
            return {};
        }
        Array<uint8_t, kPngHeaderBytes> header{};
        const auto read = stream->Read(header.data(), header.size());
        if (!read || *read != header.size() || !std::equal(kPngSignature.begin(), kPngSignature.end(), header.begin())) {
            return {};
        }
        return Pair<uint32_t, uint32_t>(ReadBigEndian32(header.data() + kPngWidthOffset), ReadBigEndian32(header.data() + kPngWidthOffset + 4));
    }

    bool IsValidClipPath(StringView clip) {
        if (!clip.starts_with(kAssetsPrefix) || !clip.ends_with(kWavExtension) || clip.size() <= kAssetsPrefix.size() + kWavExtension.size()) {
            return false;
        }
        StringView rest = clip.substr(kAssetsPrefix.size());
        while (!rest.empty()) {
            const size_t slash = rest.find('/');
            const StringView part = rest.substr(0, slash);
            if (!IsClipPart(part)) {
                return false;
            }
            rest = slash == StringView::npos ? StringView() : rest.substr(slash + 1);
            if (slash != StringView::npos && rest.empty()) {
                return false;  // a trailing slash
            }
        }
        return true;
    }

    std::expected<ArtGenSoundWritten, String> WriteSoundIntoAssets(const Path& sourceFile, const Path& provenance, const Path& assetsDir, const ArtGenSoundTarget& target,
                                                                   const ArtGenSoundSettings& settings) {
        String clipPath;
        if (!target.clip.empty() && target.name.empty()) {
            if (!IsValidClipPath(StringView(target.clip))) {
                return std::unexpected(Format("'{}' is not a clip path of the app (assets/<folders>/<name>.wav)", target.clip));
            }
            clipPath = target.clip;
        } else if (target.clip.empty() && !target.name.empty()) {
            if (!IsValidSpriteName(StringView(target.name))) {
                return std::unexpected(Format("'{}' is not a sound name (1 to {} of A-Z a-z 0-9 _ -)", target.name, kMaxSpriteNameLength));
            }
            clipPath = ArtGenGameFile(target.name, kKindAudio);
        } else {
            return std::unexpected(String("give a sound name or a clip path, one of them"));
        }

        auto bytes = ReadFileBytes(sourceFile);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        auto decoded = DecodeAudio(*bytes);
        if (!decoded) {
            return std::unexpected(Format("'{}': {}", sourceFile.View(), decoded.error()));
        }
        auto processed = ProcessArtGenSound(*decoded, settings);
        if (!processed) {
            return std::unexpected(processed.error());
        }
        auto wav = EncodeWav(processed->samples, processed->format, WavSampleFormat::Pcm16);
        if (!wav) {
            return std::unexpected(wav.error());
        }

        ArtGenSoundWritten written;
        written.clipPath = clipPath;
        written.wavFile = assetsDir / StringView(clipPath).substr(kAssetsPrefix.size());
        written.provenanceFile = ProvenanceFileOf(written.wavFile);
        written.format = processed->format;
        const ArtGenSoundStats stats = MeasureArtGenSound(*processed);
        written.seconds = stats.seconds;
        written.peakDb = stats.PeakDb();

        if (auto spelled = CheckFileCase(written.wavFile, written.provenanceFile); !spelled) {
            return std::unexpected(spelled.error());
        }
        auto record = LoadRecordIfThere(provenance);
        if (!record) {
            return std::unexpected(record.error());
        }
        const Path wavFolder = written.wavFile.Parent();
        if (const auto made = CreateDirectories(wavFolder); !made) {
            return std::unexpected(Format("cannot create '{}': {}", wavFolder.View(), made.error()));
        }
        // A game may be playing the old clip: the replace is whole, never a half-written file
        if (const auto result = WriteFileAtomically(written.wavFile, Span<const uint8_t>(wav->data(), wav->size())); !result) {
            return std::unexpected(Format("cannot write '{}': {}", written.wavFile.View(), result.error()));
        }

        // The generation's record, and what Accept did to the sound, so the clip can be made again
        // A float is written as a double: the records on disk hold its double digits, and `Value(float)` would print the shortest float form
        record->SetWith("accepted", [&](JsonWriter& writer) {
            writer.BeginObject();
            writer.Member("channels", written.format.channels);
            writer.Member("clip", clipPath);
            writer.Key("peakDb");
            writer.Value(static_cast<double>(written.peakDb));
            writer.Key("processing");
            WriteArtGenSoundSettings(writer, settings);
            writer.Member("sampleRate", written.format.sampleRate);
            writer.Member("seconds", written.seconds);
            writer.Member("source", sourceFile.View());
            writer.EndObject();
        });
        if (auto result = WriteArtGenProvenance(written.provenanceFile, *record); !result) {
            return std::unexpected(result.error());
        }
        if (auto result = RemoveLegacyProvenance(written.wavFile); !result) {
            return std::unexpected(result.error());
        }
        return written;
    }

    uint32_t ReloadAudioSourcesUsing(SceneNode& root, PoolString clip) {
        uint32_t count = 0;
        ReloadSourcesUnder(root, clip, count);
        return count;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> AcceptSoundForControl(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, SceneNode* node) {
        auto fail = [](const String& message) { return std::unexpected(ControlError{String("artgen_accept_failed"), message}); };
        const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
        if (assetsDir.Empty()) {
            return fail(String("the app has no assets folder"));
        }
        if (node != nullptr && !node->GetComponent<AudioSourceComponent>()) {
            return fail(Format("'{}' has no AudioSourceComponent", node->GetName().ToStringView()));
        }
        auto written = WriteSoundIntoAssets(Path(variant.path), Path(variant.provenancePath), assetsDir, target, settings);
        if (!written) {
            return fail(written.error());
        }
        NoteProjectFileWritten(CoreManager::GetFileSystem(), written->wavFile);
        // The old sound of this path may be cached: drop it, so a play by path and every source of the scene read the new file
        const PoolString clip = PoolString::Intern(written->clipPath);
        CoreManager::GetResourceManager().Evict(written->clipPath);
        uint32_t reloaded = 0;
        if (Scene* scene = CoreManager::GetSceneManager().GetActiveScene()) {
            reloaded = ReloadAudioSourcesUsing(scene->GetRootNode(), clip);
        }
        ArtGenAcceptAnswer reply;
        reply.clip = written->clipPath;
        reply.wav = String(written->wavFile.View());
        reply.sampleRate = written->format.sampleRate;
        reply.channels = written->format.channels;
        reply.seconds = written->seconds;
        reply.peakDb = static_cast<double>(written->peakDb);
        reply.reloadedSources = reloaded;
        if (node != nullptr) {
            auto source = node->GetComponent<AudioSourceComponent>();
            WriteArtGenStep(*source, "Use {} on {}"_format(clip.CStr(), node->GetName().CStr()), [&source, clip] {
                source->_clip = clip;
                source->ReloadClip();
            });
            reply.usedOn = String(node->GetName().ToStringView());
        }
        return reply;
    }

    namespace {

        constexpr StringView kFrameOfSprite = "sprite";
        constexpr StringView kFrameOfSet = "set";

        /// Where the written picture came from, as the provenance file records it: `crop`, `frame`, `scale` and `size`. `MakeArtGenProcessingAnswer` is the
        /// answer's mirror of it
        void WritePlacement(JsonMemberMap& accepted, const ArtGenCopied& copied) {
            accepted.SetWith("crop", [&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("h", copied.crop.h);
                writer.Member("w", copied.crop.w);
                writer.Member("x", copied.crop.x);
                writer.Member("y", copied.crop.y);
                writer.EndObject();
            });
            accepted.SetWith("frame", [&](JsonWriter& writer) { writer.Value(copied.fromSet ? kFrameOfSet : kFrameOfSprite); });
            accepted.SetWith("scale", [&](JsonWriter& writer) { writer.Value(copied.scale); });
            accepted.SetWith("size", [&](JsonWriter& writer) {
                writer.BeginArray();
                writer.Value(copied.width);
                writer.Value(copied.height);
                writer.EndArray();
            });
        }

        /// The generation's record, and what Accept did to the picture, so the sprite can be made again
        std::expected<void, String> WriteImageProvenance(const Path& source, JsonMemberMap record, StringView sprite, const ArtGenCopied& copied) {
            const Optional<int64_t> seed = SeedOf(record);
            JsonMemberMap accepted;
            WritePlacement(accepted, copied);
            accepted.SetWith("sprite", [&](JsonWriter& writer) { writer.Value(sprite); });
            accepted.SetWith("source", [&](JsonWriter& writer) { writer.Value(source.View()); });
            accepted.SetWith("seed", [&](JsonWriter& writer) {
                if (seed) {
                    writer.Value(*seed);
                } else {
                    writer.Null();
                }
            });
            accepted.SetWith("processing", [&](JsonWriter& writer) { WriteArtGenImageSettings(writer, copied.settings); });
            record.SetWith("accepted", [&](JsonWriter& writer) { accepted.Write(writer); });
            return WriteArtGenProvenance(copied.provenanceFile, record);
        }

    }  // namespace

    ArtGenProcessingAnswer MakeArtGenProcessingAnswer(const ArtGenCopied& copied) {
        ArtGenProcessingAnswer answer;
        answer.trim = copied.settings.trim;
        answer.padding = copied.settings.padding;
        answer.maxSize = copied.settings.maxSize;
        answer.crop.x = copied.crop.x;
        answer.crop.y = copied.crop.y;
        answer.crop.w = copied.crop.w;
        answer.crop.h = copied.crop.h;
        answer.scale = copied.scale;
        answer.size = {copied.width, copied.height};
        answer.frame = String(copied.fromSet ? kFrameOfSet : kFrameOfSprite);
        return answer;
    }

    std::expected<ArtGenCopied, String> CopyVariantIntoAssets(const Path& png, const Path& provenance, const Path& assetsDir, StringView sprite, const ArtGenImagePlan& plan) {
        if (!IsValidSpriteName(sprite)) {
            return std::unexpected(Format("'{}' is not a sprite name (1 to {} of A-Z a-z 0-9 _ -)", sprite, kMaxSpriteNameLength));
        }
        const StringView stem = plan.pictureStem.empty() ? sprite : StringView(plan.pictureStem);
        if (!IsValidSpriteName(stem)) {
            return std::unexpected(Format("'{}' is not a file name of a sprite", stem));
        }
        const Path folder = assetsDir / kArtGenAssetsFolder;
        ArtGenCopied copied;
        copied.pngFile = folder / Format("{}{}", stem, kPngExtension);
        copied.provenanceFile = ProvenanceFileOf(copied.pngFile);
        copied.texturePath = ArtGenGameFile(stem, kKindImage);
        copied.settings = plan.settings;
        copied.fromSet = plan.frame.has_value();
        if (auto spelled = CheckFileCase(copied.pngFile, copied.provenanceFile); !spelled) {
            return std::unexpected(spelled.error());
        }

        Optional<ArtGenPixels> processed;
        JsonMemberMap record;  // of a processed picture: what `accepted` is merged into
        if (plan.settings.IsIdentity()) {
            const auto size = ReadPngSize(png);
            if (!size) {
                return std::unexpected(Format("'{}' is not a PNG file", png.View()));
            }
            copied.width = size->first;
            copied.height = size->second;
            copied.crop = ArtGenIntRect{0, 0, static_cast<int32_t>(size->first), static_cast<int32_t>(size->second)};
        } else {
            auto pixels = ReadArtGenPng(png);
            if (!pixels) {
                return std::unexpected(pixels.error());
            }
            const Optional<ArtGenIntRect> drawn = DrawnBounds(*pixels);
            if (!drawn) {
                return std::unexpected(Format("'{}': nothing drawn: the picture is empty", png.View()));
            }
            ArtGenImageFrame frame;
            if (plan.frame) {
                if (!FrameContains(*plan.frame, *drawn)) {
                    return std::unexpected(Format("'{}' does not fit the frame of the set: it would be cut", png.View()));
                }
                frame = *plan.frame;
            } else {
                auto own = MakeArtGenFrame(Span<const ArtGenIntRect>(&*drawn, 1), static_cast<int32_t>(pixels->width), static_cast<int32_t>(pixels->height), plan.settings);
                if (!own) {
                    return std::unexpected(own.error());
                }
                frame = *own;
            }
            auto made = ProcessArtGenImage(*pixels, frame);
            if (!made) {
                return std::unexpected(Format("'{}': {}", png.View(), made.error()));
            }
            processed = std::move(*made);
            copied.width = processed->width;
            copied.height = processed->height;
            copied.crop = frame.Crop();
            copied.scale = static_cast<double>(frame.outWidth) / frame.w;
            auto loaded = LoadRecordIfThere(provenance);
            if (!loaded) {
                return std::unexpected(loaded.error());
            }
            record = std::move(*loaded);
        }

        if (const auto made = CreateDirectories(folder); !made) {
            return std::unexpected(Format("cannot create '{}': {}", folder.View(), made.error()));
        }
        if (processed) {
            if (auto result = WriteArtGenPng(copied.pngFile, *processed); !result) {
                return std::unexpected(result.error());
            }
            if (auto result = WriteImageProvenance(png, std::move(record), sprite, copied); !result) {
                return std::unexpected(result.error());
            }
        } else {
            if (auto result = CopyOver(png, copied.pngFile); !result) {
                return std::unexpected(result.error());
            }
            if (!provenance.Empty() && GetFileInfo(provenance).has_value()) {
                if (auto result = CopyOver(provenance, copied.provenanceFile); !result) {
                    return std::unexpected(result.error());
                }
            } else {
                // No record for this picture: the file an earlier accept of the name left describes another variant (its seed, its `kept`)
                if (auto result = RemoveRecord(copied.provenanceFile); !result) {
                    return std::unexpected(result.error());
                }
            }
        }
        if (auto result = RemoveLegacyProvenance(copied.pngFile); !result) {
            return std::unexpected(result.error());
        }
        return copied;
    }

    void EvictAcceptedTextures(const ArtGenCopied& copied, const Optional<AtlasWritten>& repacked, FunctionRef<bool(StringView)> evict) {
        evict(copied.texturePath);
        if (repacked) {
            evict(repacked->texturePath.ToStringView());
        }
    }

    uint32_t ReloadSpritesUsing(SceneNode& root, PoolString sprite, PoolString texturePath) {
        uint32_t count = 0;
        ReloadUnder(root, sprite, texturePath, count);
        return count;
    }

    SpriteEntry AcceptedSpriteEntry(const TextureLibrary& library, PoolString sprite, PoolString texturePath, uint32_t width, uint32_t height) {
        const Rect whole(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
        SpriteEntry entry;
        entry.name = sprite;
        entry.texturePath = texturePath;
        entry.srcRect = whole;
        const SpriteEntry* existing = library.GetSprite(sprite);
        if (existing == nullptr) {
            return entry;
        }
        // The author's opt-outs stay with the sprite: new pixels are still the same kind of picture
        KeepSpriteChoices(*existing, entry);
        if (IsPackedSprite(*existing)) {
            // The sprite stays in its atlas until the repack moves it; only the pixels it is cut from change
            entry.texturePath = existing->texturePath;
            entry.srcRect = existing->srcRect;
            SpriteSource source;
            source.texturePath = texturePath;
            source.rect = whole;
            entry.atlas->source = source;
        }
        return entry;
    }

    std::expected<bool, String> StoreSpriteEntry(TextureLibrary& library, const SpriteEntry& entry, FunctionRef<bool()> save) {
        Optional<SpriteEntry> previous;
        if (const SpriteEntry* existing = library.GetSprite(entry.name)) {
            if (IsSameSpriteEntry(*existing, entry)) {
                return false;
            }
            previous = *existing;
        }
        library.AddOrUpdate(entry);
        if (save()) {
            return true;
        }
        // Keep the library as it was on disk: the next Save of the sprite library must not write a half accept
        if (previous) {
            library.AddOrUpdate(*previous);
        } else {
            library.Remove(entry.name);
        }
        return std::unexpected(String("TextureLibrary.xml could not be saved (the log says why)"));
    }

    ArtGenLibraryBatch::ArtGenLibraryBatch(TextureLibrary& library) : _library(library), _snapshot(library.GetAll()) {}

    std::expected<bool, String> ArtGenLibraryBatch::Commit(FunctionRef<bool()> save) {
        if (!_owed) {
            return false;
        }
        if (save()) {
            return true;
        }
        Vector<PoolString> added;
        for (const SpriteEntry& entry : _library.GetAll()) {
            const bool known = std::any_of(_snapshot.begin(), _snapshot.end(), [&entry](const SpriteEntry& old) { return old.name == entry.name; });
            if (!known) {
                added.push_back(entry.name);
            }
        }
        for (const PoolString name : added) {
            _library.Remove(name);
        }
        for (const SpriteEntry& old : _snapshot) {
            const SpriteEntry* now = _library.GetSprite(old.name);
            if (now == nullptr || !IsSameSpriteEntry(old, *now)) {
                _library.AddOrUpdate(old);
            }
        }
        if (_repacked) {
            return std::unexpected(String("TextureLibrary.xml could not be saved (the log says why); an atlas file was already rewritten, so press Pack under TextureLibrary.xml in Files"));
        }
        return std::unexpected(String("TextureLibrary.xml could not be saved (the log says why)"));
    }

    ArtGenAtlasAnswer MakeArtGenAtlasAnswer(const AtlasWritten& repacked) {
        ArtGenAtlasAnswer answer;
        answer.name = String(repacked.name.ToStringView());
        answer.texturePath = String(repacked.texturePath.ToStringView());
        answer.width = repacked.width;
        answer.height = repacked.height;
        answer.members = repacked.changed.size();
        return answer;
    }

    std::expected<AcceptStored, RepackError> RepackGroupAndSave(TextureLibrary& library, StringView group, const AtlasIo& io, FunctionRef<bool()> save) {
        // The members as the saved library has them: what a failed save of the repack goes back to
        Vector<SpriteEntry> before;
        for (const PoolString member : AtlasMembers(library, group)) {
            before.push_back(*library.GetSprite(member));
        }
        auto written = WriteAtlas(library, group, PackSettingsOf(library, group), io);
        if (!written) {
            return std::unexpected(RepackError{false, std::move(written.error())});
        }
        AcceptStored result;
        const bool entriesChanged = std::any_of(before.begin(), before.end(), [&library](const SpriteEntry& old) { return !IsSameSpriteEntry(old, *library.GetSprite(old.name)); });
        if (entriesChanged) {
            if (!save()) {
                for (const SpriteEntry& old : before) {
                    library.AddOrUpdate(old);
                }
                return std::unexpected(RepackError{true, String()});
            }
            result.saved = true;
        }
        result.repacked = std::move(*written);
        return result;
    }

    std::expected<AcceptStored, String> AcceptIntoLibrary(TextureLibrary& library, const ArtGenCopied& copied, StringView sprite, const AtlasIo& io, FunctionRef<bool()> save) {
        const PoolString name = PoolString::Intern(sprite);
        const PoolString texturePath = PoolString::Intern(copied.texturePath);
        const SpriteEntry* existing = library.GetSprite(name);
        const bool packed = existing != nullptr && IsPackedSprite(*existing);
        const PoolString group = packed ? existing->atlas->name : PoolString();

        const SpriteEntry entry = AcceptedSpriteEntry(library, name, texturePath, copied.width, copied.height);
        auto stored = StoreSpriteEntry(library, entry, save);
        if (!stored) {
            return std::unexpected(Format("the PNG was already written over the app's file '{}', so the library entry was not updated: {}", copied.pngFile.View(), stored.error()));
        }
        AcceptStored result;
        result.saved = *stored;
        if (!packed) {
            return result;
        }

        auto repacked = RepackGroupAndSave(library, group.ToStringView(), io, save);
        if (!repacked) {
            if (!repacked.error().atlasWritten) {
                return std::unexpected(
                    Format("the PNG was already written over the app's file '{}' and the library points to it, but atlas '{}' could not be repacked: {}; press Pack under TextureLibrary.xml in Files",
                           copied.pngFile.View(), group.ToStringView(), repacked.error().reason));
            }
            return std::unexpected(Format("the PNG was already written over the app's file '{}' and atlas '{}' was rewritten, but TextureLibrary.xml could not be saved, so the library entries "
                                          "were not updated; press Pack under TextureLibrary.xml in Files",
                                          copied.pngFile.View(), group.ToStringView()));
        }
        repacked->saved = repacked->saved || result.saved;
        return std::move(*repacked);
    }

    namespace {

        // Global because the session's acceptors are plain function pointers; the editor is single-threaded, so there is one batch at most
        Optional<ArtGenLibraryBatch> gOpenBatch;

    }  // namespace

    void BeginAcceptBatch() {
        ASSERT(!gOpenBatch.has_value(), "BeginAcceptBatch while an accept batch is open");
        if (gOpenBatch.has_value()) {
            return;
        }
        gOpenBatch.emplace(CoreManager::GetTextureLibrary());
    }

    bool SaveGameLibraryForAccept() {
        return gOpenBatch.has_value() ? gOpenBatch->Defer() : CoreManager::GetTextureLibrary().Save();
    }

    void NoteAtlasRewrittenForAccept() {
        if (gOpenBatch.has_value()) {
            gOpenBatch->NoteRepacked();
        }
    }

    std::expected<void, ControlError> EndAcceptBatch() {
        if (!gOpenBatch.has_value()) {
            return {};
        }
        auto& library = CoreManager::GetTextureLibrary();
        auto committed = gOpenBatch->Commit([&library] { return library.Save(); });
        gOpenBatch.reset();
        if (!committed) {
            return std::unexpected(
                ControlError{String("artgen_accept_failed"), Format("{}; the PNGs of the accepted rows are in the app's assets, the library keeps its old entries", committed.error())});
        }
        return {};
    }

    std::expected<ArtGenAccepted, String> AcceptVariant(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan) {
        const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
        if (assetsDir.Empty()) {
            return std::unexpected(String("the app has no assets folder"));
        }
        auto& library = CoreManager::GetTextureLibrary();
        const auto picture = ArtGenPictureFile(library, sprite);
        if (!picture) {
            return std::unexpected(picture.error());
        }
        if (!plan.atlas.empty()) {
            // Refuse a join the library cannot take before the PNG replaces the file of the sprite
            const PoolString texturePath = PoolString::Intern(*picture);
            if (auto joined = AcceptedSpriteEntryInGroup(library, PoolString::Intern(sprite), texturePath, 0, 0, StringView(plan.atlas)); !joined) {
                return std::unexpected(joined.error());
            }
        }
        ArtGenImagePlan named = plan;
        named.pictureStem = String(PathStem(StringView(*picture)));
        auto copied = CopyVariantIntoAssets(Path(variant.path), Path(variant.provenancePath), assetsDir, sprite, named);
        if (!copied) {
            return std::unexpected(copied.error());
        }

        auto& files = CoreManager::GetFileSystem();
        // Here, so that a refusal of the library below still leaves a point of the picture that was replaced
        NoteProjectFileWritten(files, copied->pngFile);
        auto resolve = [](StringView path) { return ResolveAtlasSource(path); };
        const AtlasIo io{assetsDir, resolve};
        const auto save = [] { return SaveGameLibraryForAccept(); };
        auto stored = plan.atlas.empty() ? AcceptIntoLibrary(library, *copied, sprite, io, save) : AcceptIntoGroup(library, *copied, sprite, StringView(plan.atlas), plan.deferPack, io, save);
        if (!stored) {
            return std::unexpected(stored.error());
        }

        if (stored->repacked) {
            NoteAtlasRewrittenForAccept();
        }

        const PoolString name = PoolString::Intern(sprite);
        const PoolString texturePath = PoolString::Intern(copied->texturePath);
        // The old pictures of these paths may be cached: drop them so the reload reads the new files
        auto& resources = CoreManager::GetResourceManager();
        EvictAcceptedTextures(*copied, stored->repacked, [&resources](StringView path) { return resources.Evict(path); });
        ArtGenAccepted accepted;
        accepted.copied = std::move(*copied);
        accepted.repacked = std::move(stored->repacked);
        accepted.atlasGroup = plan.atlas;
        if (Scene* scene = CoreManager::GetSceneManager().GetActiveScene()) {
            accepted.reloadedSprites = ReloadSpritesUsing(scene->GetRootNode(), name, texturePath);
            if (accepted.repacked) {
                // The accepted sprite is reloaded above; its neighbours moved in the atlas too
                for (const PoolString member : accepted.repacked->changed) {
                    if (member != name) {
                        accepted.reloadedSprites += ReloadSpritesUsing(scene->GetRootNode(), member, PoolString{});
                    }
                }
            }
        }
        return accepted;
    }

    std::expected<void, String> UseSpriteOn(SceneNode& node, PoolString sprite) {
        auto renderer = node.GetComponent<SpriteRendererComponent>();
        if (!renderer) {
            return std::unexpected(Format("'{}' has no SpriteRendererComponent", node.GetName().ToStringView()));
        }
        WriteArtGenStep(*renderer, "Use {} on {}"_format(sprite.CStr(), node.GetName().CStr()), [&renderer, sprite] {
            renderer->_spriteId = sprite;
            renderer->ReloadTexture();
        });
        return {};
    }

    Path ProvenanceFileOf(const Path& mediaFile) {
        return Path(Format("{}{}", mediaFile.View(), kProvenanceExtension));
    }

    Path FindProvenanceFile(const Path& mediaFile) {
        Path record = ProvenanceFileOf(mediaFile);
        if (!GetFileInfo(record)) {
            Path legacy = LegacyProvenanceFileOf(mediaFile);
            if (IsLegacyRecordOf(legacy, mediaFile)) {
                return legacy;
            }
        }
        return record;
    }

    std::expected<void, String> RemoveLegacyProvenance(const Path& mediaFile) {
        const Path legacy = LegacyProvenanceFileOf(mediaFile);
        if (!IsLegacyRecordOf(legacy, mediaFile)) {
            return {};
        }
        return RemoveRecord(legacy);
    }

    std::expected<void, String> MarkProvenanceKept(const Path& file, int64_t seed, StringView date) {
        auto text = ReadTextFile(file);
        if (!text) {
            return std::unexpected(Format("cannot read '{}': {}", file.View(), text.error()));
        }
        JsonTape tape;
        if (!tape.Parse(WithoutUtf8Bom(StringView(text->data(), text->size()))) || !JsonView(tape, 0).IsObject()) {
            return std::unexpected(Format("'{}' is not a JSON object", file.View()));
        }
        JsonMemberMap record;
        record.Assign(JsonView(tape, 0), {});
        record.SetWith("kept", [&](JsonWriter& writer) {
            writer.BeginObject();
            writer.Member("date", date);
            writer.Member("seed", seed);
            writer.EndObject();
        });
        return WriteArtGenProvenance(file, record);
    }

    std::expected<ArtGenImageFrame, String> MeasureFrameForControl(const Vector<String>& pngFiles, const ArtGenImageSettings& settings) {
        Vector<ArtGenIntRect> bounds;
        int32_t width = 0;
        int32_t height = 0;
        for (const String& file : pngFiles) {
            const Path path(file);
            auto pixels = ReadArtGenPng(path);
            if (!pixels) {
                return std::unexpected(pixels.error());
            }
            const auto pixelsWidth = static_cast<int32_t>(pixels->width);
            const auto pixelsHeight = static_cast<int32_t>(pixels->height);
            if (width == 0) {
                width = pixelsWidth;
                height = pixelsHeight;
            } else if (pixelsWidth != width || pixelsHeight != height) {
                return std::unexpected(Format("'{}' is {} x {}, the others are {} x {}: one frame cannot cut pictures of different sizes", path.View(), pixelsWidth, pixelsHeight, width, height));
            }
            if (const Optional<ArtGenIntRect> drawn = DrawnBounds(*pixels)) {
                bounds.push_back(*drawn);
            }
        }
        if (bounds.empty()) {
            return std::unexpected(String("nothing drawn in any of the pictures: they are empty"));
        }
        return MakeArtGenFrame(Span<const ArtGenIntRect>(bounds.data(), bounds.size()), width, height, settings);
    }

    Optional<bool> IsInstalledForControl(StringView kind, StringView name, StringView variantProvenance) {
        const Optional<StringView> extension = GameExtensionOf(kind);
        const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
        if (!extension || !IsValidSpriteName(name) || assetsDir.Empty()) {
            return std::nullopt;
        }
        const Path media = AppMediaFile(assetsDir, name, *extension);
        return IsSameArtGenGeneration(FindProvenanceFile(media), Path(variantProvenance));
    }

    std::expected<void, ControlError> KeepForControl(StringView kind, StringView name, int64_t seed, StringView date) {
        auto fail = [](const String& message) { return std::unexpected(ControlError{String("artgen_accept_failed"), message}); };
        const Optional<StringView> extension = GameExtensionOf(kind);
        if (!extension) {
            return fail(Format("'{}' is not a kind of art (image, audio or model)", kind));
        }
        if (!IsValidSpriteName(name)) {
            return fail(Format("'{}' is not a sprite, sound or model name", name));
        }
        const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
        if (assetsDir.Empty()) {
            return fail(String("the app has no assets folder"));
        }
        const Path record = FindProvenanceFile(AppMediaFile(assetsDir, name, *extension));
        if (auto marked = MarkProvenanceKept(record, seed, date); !marked) {
            return fail(marked.error());
        }
        NoteProjectFileWritten(CoreManager::GetFileSystem(), record);
        return {};
    }

    std::expected<ArtGenAcceptAnswer, ControlError> AcceptForControl(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan, SceneNode* node) {
        auto fail = [](const String& message) { return std::unexpected(ControlError{String("artgen_accept_failed"), message}); };
        auto accepted = AcceptVariant(variant, sprite, plan);
        if (!accepted) {
            return fail(accepted.error());
        }
        ArtGenAcceptAnswer reply;
        reply.sprite = String(sprite);
        reply.texturePath = accepted->copied.texturePath;
        reply.png = String(accepted->copied.pngFile.View());
        reply.width = accepted->copied.width;
        reply.height = accepted->copied.height;
        reply.processing = MakeArtGenProcessingAnswer(accepted->copied);
        reply.reloadedSprites = accepted->reloadedSprites;
        AddAtlasKeysToReply(reply, StringView(accepted->atlasGroup), accepted->repacked);
        if (node != nullptr) {
            if (auto used = UseSpriteOn(*node, PoolString::Intern(sprite)); !used) {
                return fail(Format("accepted as '{}', but: {}", sprite, used.error()));
            }
            reply.usedOn = String(node->GetName().ToStringView());
        }
        return reply;
    }

}  // namespace BECore

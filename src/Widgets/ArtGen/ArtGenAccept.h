#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/ArtGen/ArtGenAnswers.h>
#include <Widgets/ArtGen/ArtGenImage.h>
#include <Widgets/ArtGen/ArtGenSound.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IComponent;
    class SceneNode;
    struct ArtGenVariant;

    /// Where accepted images go under the game's assets: `assets/<kArtGenAssetsFolder>/<sprite>.png`
    inline constexpr StringView kArtGenAssetsFolder = "artgen";
    inline constexpr StringView kArtGenModelExtension = ".glb";
    inline constexpr size_t kMaxSpriteNameLength = 64;
    /// What a refusal or a tooltip says of a name IsValidSpriteName() checks. A `char` array, so ImGui takes it as it is
    inline constexpr char kSpriteNameRule[] = "1 to 64 of A-Z a-z 0-9 _ -, no Windows device name";
    static_assert(kMaxSpriteNameLength == 64, "kSpriteNameRule spells the length");

    /// A sprite name the panel accepts: 1 to kMaxSpriteNameLength of `A-Z a-z 0-9 _ -` and no Windows device name (also the file name, so no path can be smuggled in)
    [[nodiscard]] bool IsValidSpriteName(StringView name);

    /// The virtual path Accept writes for @p name: `assets/artgen/<name>.png` for kind `image`, `.wav` for `audio`, `.glb` for `model`. The name
    /// is not checked here
    [[nodiscard]] String ArtGenGameFile(StringView name, StringView kind);

    /// Whether @p entry draws, or was packed from, the file at @p texturePath, ASCII case ignored: two spellings are one file on Windows and macOS
    [[nodiscard]] bool SpriteDrawsFile(const SpriteEntry& entry, StringView texturePath);

    /**
     * @brief The virtual path an accept of @p sprite writes: the sprite's own `assets/artgen/<x>.png` (its picture or its `atlas.source`) when
     * `x` is the name in the same or other letters, so a sprite renamed in case only writes over the file it has; else ArtGenGameFile.
     *
     * Refused, with the reason, when CheckNewSpritePicture refuses that path, or another sprite draws the file: its picture would be replaced.
     * No files are read and nothing is interned.
     */
    [[nodiscard]] std::expected<String, String> ArtGenPictureFile(const TextureLibrary& library, StringView sprite);

    /// The pixel size from the IHDR chunk of a PNG file, or empty when the file is not a PNG
    [[nodiscard]] Optional<Pair<uint32_t, uint32_t>> ReadPngSize(const Path& file);

    /// What CopyVariantIntoAssets wrote
    struct ArtGenCopied {
        String texturePath;  // the virtual path a TextureLibrary entry names: "assets/artgen/<sprite>.png"
        Path pngFile;
        Path provenanceFile;
        uint32_t width = 0;  // the written file's size
        uint32_t height = 0;
        ArtGenIntRect crop;  // the part of the source that was kept
        double scale = 1.0;  // written size over the crop's
        ArtGenImageSettings settings;
        bool fromSet = false;  // the crop came from the frame of a set, not from this image alone
    };

    /**
     * @brief Writes a generated PNG and its provenance file into @p assetsDir (the game's top `assets` layer) as `artgen/<sprite>.png` and
     * `artgen/<sprite>.png.artgen.json`, replacing an earlier accept of the same name (`plan.pictureStem` names the file instead of @p sprite, the
     * record still says @p sprite). A legacy record of the picture goes (RemoveLegacyProvenance). No services: the caller names the folder.
     *
     * With an identity plan both files are copied byte for byte. Otherwise the PNG is cut and scaled by the plan's frame (or, with none, by
     * the frame over this image's own drawn box), and the provenance is the generation's record plus `accepted`. A picture with nothing drawn,
     * or one the plan's frame would cut, is an error and nothing is written.
     *
     * Any other plan merges into the generation's record, so one that is there and does not read is an error and nothing is written.
     *
     * A variant with no provenance file (@p provenance empty or missing) leaves none of an earlier accept of the name: the identity plan
     * removes it, the legacy one too (a missing file is fine, a failed removal is an error), the other plans write a record with `accepted` only.
     */
    std::expected<ArtGenCopied, String> CopyVariantIntoAssets(const Path& png, const Path& provenance, const Path& assetsDir, StringView sprite, const ArtGenImagePlan& plan);

    /**
     * @brief The cache step of an accept: calls @p evict with the picture's path and, for a repacked sprite, the atlas's path. @p evict is
     * `ResourceManager::Evict` in the editor; a holder of a texture (the Sprite Library, a canvas image) finds the evict with
     * `IsEvictedHandle`, and the test that ties the two is this function's.
     */
    void EvictAcceptedTextures(const ArtGenCopied& copied, const Optional<AtlasWritten>& repacked, FunctionRef<bool(StringView)> evict);

    /// Calls ReloadTexture on every SpriteRendererComponent under @p root that names @p sprite or @p texturePath; returns how many
    uint32_t ReloadSpritesUsing(SceneNode& root, PoolString sprite, PoolString texturePath);

    /**
     * @brief The entry Accept stores for @p sprite once its picture is the whole PNG at @p texturePath of @p width x @p height.
     *
     * A sprite with no entry or no `atlas` link gets the whole image. One in an atlas group keeps its link (group and pack settings):
     * unpacked, it points to the new file; packed, it keeps its place in the atlas (texture and rect) and only its `atlas.source` becomes
     * the new file, so the repack cuts the new picture. No files, no services.
     */
    [[nodiscard]] SpriteEntry AcceptedSpriteEntry(const TextureLibrary& library, PoolString sprite, PoolString texturePath, uint32_t width, uint32_t height);

    /**
     * @brief Puts @p entry into @p library and calls @p save once; an entry the library already holds is left alone and nothing is saved, so a
     * switch or re-accept of an unchanged sprite does not rewrite TextureLibrary.xml.
     *
     * @return Whether it saved. When @p save fails the library goes back to what it was and the answer is the reason.
     */
    std::expected<bool, String> StoreSpriteEntry(TextureLibrary& library, const SpriteEntry& entry, FunctionRef<bool()> save);

    /// What AcceptIntoLibrary did
    struct AcceptStored {
        bool saved = false;               // the library was saved (once for the entry, once more when the repack moved members)
        Optional<AtlasWritten> repacked;  // engaged when the sprite was packed and its group was repacked
    };

    /// Whether every field of the two entries is equal, the atlas link and the opt-outs too
    [[nodiscard]] bool IsSameSpriteEntry(const SpriteEntry& a, const SpriteEntry& b);

    /// Why RepackGroupAndSave failed: the atlas could not be written (@p reason says why; the library and the old atlas file are as they were),
    /// or it was written and the save failed (no reason; the members are back to what the library held, the atlas file is replaced)
    struct RepackError {
        bool atlasWritten = false;
        String reason;
    };

    /**
     * @brief The repack both ways into an atlas share: `WriteAtlas` of @p group with the settings it was last packed with (`PackSettingsOf`;
     * the defaults for a new group) first, then @p save once when the repack moved a member.
     *
     * When WriteAtlas fails, the library and the old atlas file are as they were. When the save fails, the members go back to what the library
     * held before the call, and the atlas file is already replaced. The returned `AcceptStored` has `saved` set when this call saved and
     * `repacked` set to the atlas written. The callers word the errors.
     */
    std::expected<AcceptStored, RepackError> RepackGroupAndSave(TextureLibrary& library, StringView group, const AtlasIo& io, FunctionRef<bool()> save);

    /**
     * @brief The library side of Accept of the PNG @p copied as @p sprite: stores `AcceptedSpriteEntry` and, for a packed sprite, repacks its
     * group (RepackGroupAndSave, which has the order and what a failure leaves). No services.
     *
     * A sprite with no atlas link is only stored, as StoreSpriteEntry does. The new `atlas.source` is saved before the repack, so it stays
     * when the repack fails; each error says the PNG was already written over the game's file and that Pack under TextureLibrary.xml in Files
     * finishes it.
     */
    std::expected<AcceptStored, String> AcceptIntoLibrary(TextureLibrary& library, const ArtGenCopied& copied, StringView sprite, const AtlasIo& io, FunctionRef<bool()> save);

    /**
     * @brief Several accepts that owe the library one save, not one each (Accept all of a set of images).
     *
     * The constructor copies the library's entries. `Defer` is the `save` of AcceptIntoLibrary and StoreSpriteEntry: it notes that a save is
     * owed and says it went through, so the library is only changed in memory. `Commit` then saves once. When that save fails the library
     * goes back to the copy (entries the batch added are removed, entries it replaced or repacked come back): a snapshot, because a repack
     * changes several members and per-row undo would have to know all of them. No services: the caller gives the save.
     *
     * The library must outlive the batch and not be changed by anything but the accepts between the constructor and Commit.
     */
    class ArtGenLibraryBatch {
    public:
        explicit ArtGenLibraryBatch(TextureLibrary& library);

        /// @return true: the save is only owed
        bool Defer() {
            _owed = true;
            return true;
        }

        /// A row rewrote an atlas file on disk; a failed Commit then says the old member rects no longer match it (Pack under TextureLibrary.xml in Files repairs that)
        void NoteRepacked() {
            _repacked = true;
        }

        /// @return false and nothing saved when no accept changed the library; true after one successful @p save; else the reason, with the library as it was at construction
        std::expected<bool, String> Commit(FunctionRef<bool()> save);

    private:
        TextureLibrary& _library;
        Vector<SpriteEntry> _snapshot;
        bool _owed = false;
        bool _repacked = false;
    };

    /// What `artgen_accept` answers as `atlas` when an atlas was written
    [[nodiscard]] ArtGenAtlasAnswer MakeArtGenAtlasAnswer(const AtlasWritten& repacked);

    /// The `processing` an image accept answers: the settings it was made with and the placement of the written picture (`crop`, `scale`, `size`,
    /// `frame`: `set` when the crop came from the frame of a set, else `sprite`). The provenance file records the same placement, written by hand
    [[nodiscard]] ArtGenProcessingAnswer MakeArtGenProcessingAnswer(const ArtGenCopied& copied);

    /// What AcceptVariant did
    struct ArtGenAccepted {
        ArtGenCopied copied;
        uint32_t reloadedSprites = 0;
        Optional<AtlasWritten> repacked;  // the atlas of a packed sprite, written again
        String atlasGroup;                // the group the plan named (`ArtGenImagePlan::atlas`); empty: none
    };

    /**
     * @brief Accept of the Generate panel and of `artgen_accept`: the variant becomes the game's sprite @p sprite.
     *
     * The file is ArtGenPictureFile's, and its refusal comes before anything is written.
     *
     * Copies it into the game's assets (CopyVariantIntoAssets with @p plan), adds or replaces the TextureLibrary entry (the whole written image; a
     * sprite of an atlas group keeps its link, and a packed one has its atlas repacked, see AcceptIntoLibrary) and saves the library, drops the old
     * textures of the paths from the resource cache and reloads every sprite of the active scene that uses them, so the new picture shows at once. Fails without changing the library when the game has
     * no assets folder or the library cannot be saved (TextureLibrary::Save). While an accept batch is open (BeginAcceptBatch) the library is changed in memory only and
     * EndAcceptBatch saves it.
     *
     * With `plan.atlas` the sprite joins that group and the group is packed (`AcceptIntoGroup`; not packed with `plan.deferPack`, the caller
     * packs once later, inside the same batch). A packed member of another group is refused before anything is written.
     */
    std::expected<ArtGenAccepted, String> AcceptVariant(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan);

    /**
     * @brief Opens the editor's accept batch: the AcceptVariant calls until EndAcceptBatch save the game's TextureLibrary.xml once, at the end.
     * A Begin while one is open is a bug (it asserts and changes nothing).
     *
     * The batch is one file-local object, not a parameter, because the session's acceptors are plain function pointers that carry no state;
     * the editor is single-threaded, so there is never more than one.
     */
    void BeginAcceptBatch();

    /**
     * @brief Closes the batch BeginAcceptBatch opened, saving the game's library once when an accept changed it; ok when none is open.
     *
     * A failed save puts the library back to what it was at Begin and is `artgen_accept_failed`: the PNGs of the batch are already in the
     * game's assets, the library keeps its old entries.
     */
    std::expected<void, ControlError> EndAcceptBatch();

    /// The save of the game's library that every step of an accept calls (`AcceptIntoLibrary`, `AcceptIntoGroup`, `PackAtlasForControl`): with
    /// an accept batch open it only owes the save to the batch (true), else it writes TextureLibrary.xml now. So nothing writes the file
    /// before EndAcceptBatch
    bool SaveGameLibraryForAccept();

    /// A step wrote an atlas file: with a batch open, a failed EndAcceptBatch then says the old member rects no longer match it. Nothing
    /// without a batch
    void NoteAtlasRewrittenForAccept();

    /// Puts the sprite on @p node's SpriteRendererComponent and reloads it, as one step of the scene edit history (@p node is in the active scene);
    /// fails when the node has none
    std::expected<void, String> UseSpriteOn(SceneNode& node, PoolString sprite);

    /// Where an accepted sound goes: `assets/artgen/<name>.wav` (a sprite name's rules), or over the game's clip at `clip`, a fixed path its
    /// code plays (`assets/sounds/move.wav`); exactly one of them
    struct ArtGenSoundTarget {
        String name;
        String clip;
    };

    /// A clip path Accept may write: `assets/<folders>/<file>.wav`, each part of `A-Z a-z 0-9 _ - .` and none `..`, so nothing leaves the
    /// game's assets
    [[nodiscard]] bool IsValidClipPath(StringView clip);

    /// What WriteSoundIntoAssets wrote
    struct ArtGenSoundWritten {
        String clipPath;  // the virtual path a game plays: "assets/..."
        Path wavFile;
        Path provenanceFile;
        AudioFormat format;
        double seconds = 0.0;
        float peakDb = 0.0f;
    };

    /**
     * @brief Decodes the generated sound @p sourceFile, processes it (ProcessArtGenSound with @p settings) and writes it as a 16-bit WAV into
     * @p assetsDir (the game's top `assets` layer) at @p target, with `<file>.artgen.json` (ProvenanceFileOf): the generation's provenance plus
     * `accepted` (the settings, the source file, the result). A legacy record of the clip goes. No services: the caller names the folder.
     */
    std::expected<ArtGenSoundWritten, String> WriteSoundIntoAssets(const Path& sourceFile, const Path& provenance, const Path& assetsDir, const ArtGenSoundTarget& target,
                                                                   const ArtGenSoundSettings& settings);

    /// Calls ReloadClip on every AudioSourceComponent under @p root whose clip is @p clip; returns how many
    uint32_t ReloadAudioSourcesUsing(SceneNode& root, PoolString clip);

    /**
     * @brief The editor's ArtGenSession::SoundAcceptor: WriteSoundIntoAssets into the game's assets, the old clip of that path evicted from
     * the resource cache and every AudioSourceComponent of the active scene that names it reloaded; with @p node, the clip put on its
     * AudioSourceComponent, as one step of the scene edit history, which takes back the node's clip and none of the files.
     *
     * Answers the sound members of `ArtGenAcceptAnswer`; a failure is `artgen_accept_failed`.
     */
    std::expected<ArtGenAcceptAnswer, ControlError> AcceptSoundForControl(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, SceneNode* node);

    /**
     * @brief The editor's ArtGenSession::Acceptor: AcceptVariant, then UseSpriteOn @p node when one is given.
     *
     * Answers the image members of `ArtGenAcceptAnswer` (the size is the written file's); a failure is `artgen_accept_failed` with the reason.
     */
    std::expected<ArtGenAcceptAnswer, ControlError> AcceptForControl(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan, SceneNode* node);

    /**
     * @brief The editor's ArtGenSession::FrameMeasurer: decodes each of @p pngFiles one at a time (a 1024 square is about 4 MB, freed before the
     * next) and makes the frame over the union of their drawn boxes with MakeArtGenFrame. A picture with nothing drawn adds nothing; an error
     * when none has anything drawn, a file cannot be read or the sizes differ (one frame cannot cut pictures of different sizes).
     */
    std::expected<ArtGenImageFrame, String> MeasureFrameForControl(const Vector<String>& pngFiles, const ArtGenImageSettings& settings);

    /// The members of the object in the record file @p file; an empty path is an empty record, a file that is missing, cannot be read or holds no
    /// JSON object is an error that names it
    [[nodiscard]] std::expected<JsonMemberMap, String> LoadArtGenProvenance(const Path& file);

    /// LoadArtGenProvenance with every error read as an empty record
    [[deprecated("use LoadArtGenProvenance")]] [[nodiscard]] JsonMemberMap ReadArtGenProvenance(const Path& file);

    /// Whether the two record files are of one generation: every member but `accepted` and `kept`, which an accept and a Keep add, is equal.
    /// None when either file is not there to read
    [[nodiscard]] Optional<bool> IsSameArtGenGeneration(const Path& appRecord, const Path& variantRecord);

    /// Writes @p record as a provenance file, atomically, with its keys sorted. The service writes the `.artgen.json` record and Accept merges
    /// `accepted` and `kept` into it, so every other key is a payload of another program that no struct of the engine types
    std::expected<void, String> WriteArtGenProvenance(const Path& file, const JsonMemberMap& record);

    /// Runs @p write, which writes into @p component of a node of the active scene, as one step of the scene edit history
    void WriteArtGenStep(IComponent& component, StringView label, FunctionRef<void()> write);

    /// The provenance record an accept writes beside a game's image, clip or model: `<file name>.artgen.json`, so media files of one stem have
    /// one each
    [[nodiscard]] Path ProvenanceFileOf(const Path& mediaFile);

    /**
     * @brief The record of @p mediaFile to read or mark: ProvenanceFileOf when it is there, else the legacy `<stem>.artgen.json` when that is
     * this file's, else ProvenanceFileOf.
     *
     * A legacy record is the file's when its `accepted` names it (`sprite` the stem of a `.png`, `clip` or `model` the file name) or, with no
     * `accepted`, when its `kind` (absent: `image`) is the file's; names compared ignoring ASCII case. Anything else is another file's.
     */
    [[nodiscard]] Path FindProvenanceFile(const Path& mediaFile);

    /// Removes the legacy record of @p mediaFile when it is this file's (FindProvenanceFile's rule): a writer's step once the new record is
    /// written or none is wanted. An error names the file that cannot be removed
    std::expected<void, String> RemoveLegacyProvenance(const Path& mediaFile);

    /// Refuses a write where the folder holds @p media or its @p record in other letters: on Windows and macOS it would be that file
    std::expected<void, String> CheckFileCase(const Path& media, const Path& record);

    /// Adds `"kept": {"seed", "date"}` to the provenance file @p file (replacing an earlier one), the rest of it as it was, written atomically;
    /// a missing or unreadable file is an error that names it. The provenance records of an accept are by hand too: they merge into the
    /// document the service wrote, whose other keys stay as they are
    std::expected<void, String> MarkProvenanceKept(const Path& file, int64_t seed, StringView date);

    /**
     * @brief The editor's ArtGenSession::Keeper: MarkProvenanceKept on the record (FindProvenanceFile) of the game's file of the sprite, clip or
     * model @p name (@p kind `image`, `audio` or `model`) under the top `assets` layer, the file found in other letters too. A failure is
     * `artgen_accept_failed` with the reason.
     */
    std::expected<void, ControlError> KeepForControl(StringView kind, StringView name, int64_t seed, StringView date);

    /**
     * @brief The editor's ArtGenSession::InstalledCheck: IsSameArtGenGeneration of the record beside the game's file of @p name (@p kind and the
     * folder as KeepForControl's) and of the record @p variantProvenance (a real path). None too for a name or a kind that names no file.
     */
    [[nodiscard]] Optional<bool> IsInstalledForControl(StringView kind, StringView name, StringView variantProvenance);

}  // namespace BECore

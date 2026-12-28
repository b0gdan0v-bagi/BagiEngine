#include "AssetImport.h"

#include <BECore/Audio/AudioDecode.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <BECore/Utils/AsciiText.h>
#include <CoreSDL/ImageFile.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetReplaceSprites.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>

namespace BECore {

    namespace {

        constexpr StringView kAssetsMount = "assets";
        constexpr StringView kPngExtension = ".png";
        constexpr StringView kHeightMapExtension = ".r16";
        constexpr StringView kTextureLibraryFile = "config/TextureLibrary.xml";
        constexpr StringView kScriptExtensions[] = {kScriptExtension, ".lua"};

        /// The first bytes of the font files the engine loads
        constexpr Array<uint8_t, 4> kTrueTypeMagic = {0x00, 0x01, 0x00, 0x00};
        constexpr Array<uint8_t, 4> kTrueTypeAppleMagic = {'t', 'r', 'u', 'e'};
        constexpr Array<uint8_t, 4> kOpenTypeMagic = {'O', 'T', 'T', 'O'};

        std::unexpected<AssetImportError> Refuse(AssetImportCode code, String message) {
            return std::unexpected(AssetImportError{code, std::move(message)});
        }

        bool StartsWithMagic(Span<const uint8_t> bytes, const Array<uint8_t, 4>& magic) {
            return bytes.size() >= magic.size() && eastl::equal(magic.begin(), magic.end(), bytes.begin());
        }

        std::expected<FileInfo, AssetImportError> FindSourceFile(StringView source) {
            const Optional<FileInfo> info = GetFileInfo(source);
            if (!info || info->kind != FileKind::File) {
                return Refuse(AssetImportCode::SourceNotFound, Format("'{}' is not an existing file", ShownClientText(source)));
            }
            return *info;
        }

        bool IsImportedKind(AssetKind kind) {
            return !DefaultImportFolder(kind).empty();
        }

        /// The sentence for a file that no import takes, naming the door that does
        String UnsupportedSentence(StringView source, StringView extension, AssetKind kind) {
            const String shown = ShownClientText(PathFilename(source));
            for (const StringView script : kScriptExtensions) {
                if (extension == script) {
                    return Format("'{}' is a script: write it with script_write", shown);
                }
            }
            if (kind == AssetKind::None) {
                return Format(
                    "'{}' is not a file the engine reads: an import takes a picture (.png .jpg .jpeg .bmp), a sound (.wav .ogg .flac), a font (.ttf .otf), a model (.glb) or a height map (.r16)",
                    shown);
            }
            return Format("'{}' is a {} file, which an import does not bring in: a scene, node file, screen, material or config is made with the doc_* and scene_* tools", shown,
                          EnumUtils<AssetKind>::ToString(kind));
        }

        /// The virtual folder for the request: @p given or the default of @p kind, as a path without a trailing slash
        std::expected<String, AssetImportError> ImportFolder(StringView given, AssetKind kind) {
            StringView folder = given.empty() ? DefaultImportFolder(kind) : given;
            if (folder.ends_with('/')) {
                folder.remove_suffix(1);
            }
            const String rule = Format("a folder is '{0}' or '{0}/<part>/...', each part made of A-Z a-z 0-9 _ - and at most {1} deep", kAssetsMount, kMaxImportFolderDepth);
            if (folder == kAssetsMount) {
                return String(folder);
            }
            if (!folder.starts_with(kAssetsMount) || folder.size() <= kAssetsMount.size() || folder[kAssetsMount.size()] != '/') {
                return Refuse(AssetImportCode::InvalidParams, Format("The folder '{}' is not under assets: {}", ShownClientText(given), rule));
            }
            size_t depth = 0;
            StringView rest = folder.substr(kAssetsMount.size() + 1);
            while (true) {
                const size_t slash = rest.find('/');
                if (!IsAssetStem(rest.substr(0, slash), false)) {
                    return Refuse(AssetImportCode::InvalidParams, Format("The folder '{}' has a part that is no name: {}", ShownClientText(given), rule));
                }
                ++depth;
                if (slash == StringView::npos) {
                    break;
                }
                rest = rest.substr(slash + 1);
            }
            if (depth > kMaxImportFolderDepth) {
                return Refuse(AssetImportCode::InvalidParams, Format("The folder '{}' is too deep: {}", ShownClientText(given), rule));
            }
            return String(folder);
        }

        struct Judged {
            Optional<uint32_t> width;
            Optional<uint32_t> height;
            Optional<ModelReport> model;
        };

        /// Whether @p bytes are what the extension of @p source says, as far as the engine can tell cheaply; a picture also gives its size
        std::expected<Judged, AssetImportError> JudgeContent(AssetKind kind, const Path& source, Span<const uint8_t> bytes) {
            const String shown = ShownClientText(source.Filename().View());
            switch (kind) {
                case AssetKind::Texture: {
                    const auto image = ReadImageFile(source, kMaxImportImageSide);
                    if (!image) {
                        return Refuse(AssetImportCode::UnsupportedAsset, Format("'{}' is not a picture the engine reads: {}", shown, image.error()));
                    }
                    return Judged{image->width, image->height};
                }
                case AssetKind::Sound: {
                    const auto sound = DecodeAudio(bytes);
                    if (!sound) {
                        return Refuse(AssetImportCode::UnsupportedAsset, Format("'{}' is not a sound the engine reads: {}", shown, sound.error()));
                    }
                    return Judged{};
                }
                case AssetKind::Font:
                    if (!StartsWithMagic(bytes, kTrueTypeMagic) && !StartsWithMagic(bytes, kTrueTypeAppleMagic) && !StartsWithMagic(bytes, kOpenTypeMagic)) {
                        return Refuse(AssetImportCode::UnsupportedAsset, Format("'{}' is not a TrueType or OpenType font: its first bytes say another format", shown));
                    }
                    return Judged{};
                case AssetKind::HeightMap: {
                    const auto side = FindR16Side(bytes);
                    if (!side) {
                        return Refuse(AssetImportCode::UnsupportedAsset, Format("'{}' is not a height map: {}", shown, side.error()));
                    }
                    return Judged{*side, *side};
                }
                default: {
                    auto report = InspectModel(bytes);
                    if (!report) {
                        return Refuse(AssetImportCode::UnsupportedAsset, Format("'{}' is not a model the engine reads: {}", shown, report.error()));
                    }
                    return Judged{{}, {}, std::move(*report)};
                }
            }
        }

        struct HeightMapOfPicture {
            Vector<uint8_t> bytes;  ///< of the `.r16` file
            uint32_t side = 0;
        };

        /// The height map of the 16-bit grayscale PNG @p bytes: its samples row by row from the top, little-endian
        std::expected<HeightMapOfPicture, AssetImportError> ConvertToHeightMap(StringView source, Span<const uint8_t> bytes) {
            const String shown = ShownClientText(PathFilename(source));
            const auto refuse = [&shown](StringView why) { return Refuse(AssetImportCode::UnsupportedAsset, Format("'{}' makes no height map: {}", shown, why)); };
            const auto image = DecodeGray16Png(bytes, kMaxHeightFieldSide);
            if (!image) {
                return refuse(image.error());
            }
            if (image->width != image->height || !IsHeightFieldSide(image->width)) {
                return refuse(Format("the picture is {}x{}, not a square with a side of 2^m + 1 from {} to {}", image->width, image->height, kMinHeightFieldSide, kMaxHeightFieldSide));
            }

            HeightMapOfPicture map;
            map.side = image->width;
            map.bytes.reserve(image->samples.size() * sizeof(uint16_t));
            for (const uint16_t sample : image->samples) {
                map.bytes.push_back(static_cast<uint8_t>(sample & 0xFF));
                map.bytes.push_back(static_cast<uint8_t>(sample >> 8));
            }
            return map;
        }

        /// What a plan that writes over @p file needs to know of it
        std::expected<AssetReplacement, AssetImportError> ReadReplaced(const FileSystem& fileSystem, const Path& file, AssetKind kind, bool keepBytes) {
            AssetReplacement replaced;
            replaced.fileSystem = &fileSystem;
            if (kind == AssetKind::Texture) {
                if (const auto old = ReadImageFile(file, kMaxImportImageSide)) {
                    replaced.oldWidth = old->width;
                    replaced.oldHeight = old->height;
                }
            }
            if (keepBytes) {
                auto bytes = ReadFileBytes(file.View(), kMaxImportBytes);
                if (!bytes) {
                    return Refuse(AssetImportCode::ImportFailed, Format("'{}' could not be read, so it could not be put back: {}", file.View(), bytes.error()));
                }
                replaced.oldBytes = std::move(*bytes);
            }
            return replaced;
        }

        void TakeInWritten(const AssetImportServices& services, StringView path, AssetKind kind) {
            const PoolString name = PoolString::Intern(path);
            if (services.takeIn) {
                (*services.takeIn)(name);
                return;
            }
            services.evict(path);
            if (kind == AssetKind::HeightMap) {
                services.reloadHeightMap(name);
            }
        }

        /// Brings the sprites of a replaced picture up to it and has the holders of every written file take it in
        void FollowReplacement(const AssetImportPlan& plan, const AssetImportServices& services, AssetImported& imported) {
            Vector<PoolString> atlases;
            if (plan.kind == AssetKind::Texture && services.library != nullptr) {
                const FileSystem& files = *plan.replaced->fileSystem;
                const auto resolve = [&files](StringView path) { return files.ResolveContentPath(path); };
                const AtlasIo io{files.GetMountedPath(MountPoints::assets), resolve};
                ReplacedPicture picture{PoolString::Intern(plan.path), std::nullopt, {*plan.width, *plan.height}};
                if (plan.replaced->oldWidth && plan.replaced->oldHeight) {
                    picture.oldSize = ImageSize{*plan.replaced->oldWidth, *plan.replaced->oldHeight};
                }
                ReplacedSprites sprites = UpdateSpritesOfReplaced(*services.library, picture, io, services.saveLibrary);
                imported.savedLibrary = imported.savedLibrary || sprites.savedLibrary;
                imported.warnings = std::move(sprites.warnings);
                atlases = std::move(sprites.atlases);
            }
            if (plan.kind == AssetKind::Font) {
                imported.warnings.push_back(Format("Texts already shown keep the old '{}' until their scene is loaded again", plan.path));
            }
            TakeInWritten(services, plan.path, plan.kind);
            for (const PoolString atlas : atlases) {
                TakeInWritten(services, atlas.ToStringView(), AssetKind::Texture);
                imported.written.push_back(String(atlas.ToStringView()));
            }
        }

        /// A link on the way from the folder of the mount down to the target would lead the write to wherever it points
        bool IsReachedThroughLink(const Path& target, const Path& mountRoot) {
            for (Path step = target.Parent(); step != mountRoot && !step.Empty() && step.IsUnder(mountRoot); step = step.Parent()) {
                if (IsSymbolicLink(step.View())) {
                    return true;
                }
            }
            return false;
        }

        /// The entry of @p directory that is the folder @p part, spelled as the highest layer that has the folder spells it (the part itself where that
        /// layer has it in that case)
        Optional<String> FindFolderSpelling(Span<const Path> layers, StringView directory, StringView part) {
            Optional<String> spelling;
            // Lowest layer first, so a later one decides the spelling; a layer without the folder has no say
            for (const Path& layer : layers) {
                const Path folder = directory.empty() ? layer : layer / directory;
                Optional<String> own;
                static_cast<void>(WalkDirectory(folder.View(), WalkMode::Folder, [&](StringView entry, FileKind kind) {
                    if (kind == FileKind::Directory && AsciiText::EqualsIgnoreCase(entry, part)) {
                        own = String(entry);
                        return entry != part;
                    }
                    return true;
                }));
                if (own) {
                    spelling = std::move(own);
                }
            }
            return spelling;
        }

        /// @p folder, `assets` or below it, with every part the content has spelled as the disk does: a path that differs in case alone is
        /// one folder on macOS and Windows and two elsewhere
        String FolderAsOnDisk(const FileSystem& fileSystem, StringView folder) {
            if (folder.size() <= kAssetsMount.size()) {
                return String(folder);
            }
            const Vector<Path> layers = fileSystem.GetMountLayers(MountPoints::assets.ToPoolString());
            String below;
            StringView rest = folder.substr(kAssetsMount.size() + 1);
            while (!rest.empty()) {
                const size_t slash = rest.find('/');
                const Optional<String> found = FindFolderSpelling({layers.data(), layers.size()}, below, rest.substr(0, slash));
                if (!found) {
                    break;
                }
                below += below.empty() ? "" : "/";
                below += *found;
                rest = slash == StringView::npos ? StringView() : rest.substr(slash + 1);
            }
            // The parts no layer has, and those after them, keep the caller's spelling
            if (!below.empty() && !rest.empty()) {
                below += "/";
            }
            below.append(rest.data(), rest.size());
            return Format("{}/{}", kAssetsMount, below);
        }

    }  // namespace

    StringView DefaultImportFolder(AssetKind kind) {
        switch (kind) {
            case AssetKind::Texture:
                return "assets/textures";
            case AssetKind::Font:
                return "assets/fonts";
            case AssetKind::Sound:
                return "assets/sounds";
            case AssetKind::Model:
                return "assets/models";
            case AssetKind::HeightMap:
                return "assets/terrain";
            default:
                return {};
        }
    }

    std::expected<Vector<uint8_t>, AssetImportError> ReadImportSource(StringView source) {
        const auto info = FindSourceFile(source);
        if (!info) {
            return std::unexpected(info.error());
        }
        if (info->size > kMaxImportBytes) {
            return Refuse(AssetImportCode::InvalidParams, Format("'{}' is {} bytes, over the {} an import takes", ShownClientText(PathFilename(source)), info->size, kMaxImportBytes));
        }
        auto bytes = ReadFileBytes(source, kMaxImportBytes);
        if (!bytes) {
            return Refuse(AssetImportCode::ImportFailed, Format("'{}' could not be read: {}", ShownClientText(source), bytes.error()));
        }
        return std::move(*bytes);
    }

    std::expected<AssetNames, AssetImportError> CheckAssetNames(AssetKind kind, StringView folder, StringView stem, StringView extension, StringView sprite, const TextureLibrary* library) {
        auto chosen = ImportFolder(folder, kind);
        if (!chosen) {
            return std::unexpected(std::move(chosen.error()));
        }

        if (stem.size() > kMaxImportNameLength || !IsAssetStem(stem, true)) {
            return Refuse(AssetImportCode::InvalidParams, Format("The name '{}' is not a file name: it is made of A-Z a-z 0-9 _ - and single dots between them, at most {} long; give name",
                                                                 ShownClientText(stem), kMaxImportNameLength));
        }

        AssetNames names;
        names.kind = kind;
        names.folder = std::move(*chosen);
        names.fileName = Format("{}{}", stem, extension);
        if (!sprite.empty()) {
            if (kind != AssetKind::Texture) {
                return Refuse(AssetImportCode::InvalidParams, Format("A sprite entry is for a picture, and '{}' is a {}", ShownClientText(names.fileName), EnumUtils<AssetKind>::ToString(kind)));
            }
            if (library == nullptr) {
                return Refuse(AssetImportCode::InvalidParams, String("The app has no sprite library to take a sprite entry"));
            }
            if (!IsValidSpriteName(sprite)) {
                return Refuse(AssetImportCode::InvalidParams, Format("The sprite name '{}' is made of A-Z a-z 0-9 _ -, at most {} long", ShownClientText(sprite), kMaxSpriteNameLength));
            }
            names.sprite = String(sprite);
        }
        return names;
    }

    std::expected<Path, String> FindAssetWriteTarget(const FileSystem& fileSystem, StringView path) {
        const Path mountRoot = fileSystem.GetMountedPath(MountPoints::assets.ToPoolString());
        Path target = fileSystem.PathInTopLayer(path);
        if (mountRoot.Empty() || target.Empty()) {
            return std::unexpected(String("The app has no assets folder to write into"));
        }
        if (!target.IsUnder(mountRoot) || IsSymbolicLink(target.View()) || IsReachedThroughLink(target, mountRoot)) {
            return std::unexpected(Format("'{}' would be written through a symbolic link or outside the assets folder {}", ShownClientText(path), mountRoot.View()));
        }
        return target;
    }

    std::expected<AssetImportPlan, AssetImportError> PlaceAsset(const FileSystem& fileSystem, AssetNames names, const TextureLibrary* library, bool replace) {
        names.folder = FolderAsOnDisk(fileSystem, names.folder);
        String path = Format("{}/{}", names.folder, names.fileName);
        const Optional<String> listed = replace ? FindListedAsset(fileSystem, path) : Optional<String>();
        if (listed && *listed != path) {
            // An import writes its extension in lower case, so a file that differs there alone could be replaced under no name the caller can give
            const size_t stem = path.size() - PathExtension(path).size();
            if (StringView(*listed).substr(0, stem) != StringView(path).substr(0, stem)) {
                return Refuse(AssetImportCode::AssetExists,
                              Format("'{}' is taken: the content has it as '{}', and names that differ only in case are one file on macOS and Windows; write that spelling", path, *listed));
            }
            path = *listed;
        }

        if (!listed) {
            const StringView mountFolder = names.folder.size() > kAssetsMount.size() ? StringView(names.folder).substr(kAssetsMount.size() + 1) : StringView();
            if (auto free = CheckAssetNameFree(fileSystem, MountPoints::assets.ToPoolString(), mountFolder, names.fileName); !free) {
                return Refuse(AssetImportCode::AssetExists, Format("{}; a new file does not replace one", free.error()));
            }
        }
        if (names.sprite) {
            if (library->GetSprite(PoolString::Intern(*names.sprite)) != nullptr) {
                return Refuse(AssetImportCode::SpriteExists, Format("The sprite '{}' is in the library already", ShownClientText(*names.sprite)));
            }
            if (const SpriteEntry* const other = library->FindOtherCase(*names.sprite)) {
                return Refuse(AssetImportCode::SpriteExists, OtherCaseError(*names.sprite, other->name.ToStringView()));
            }
        }

        AssetImportPlan plan;
        plan.fileSystem = &fileSystem;
        if (listed) {
            auto change = CheckAssetChange(fileSystem, path);
            if (!change) {
                return Refuse(AssetImportCode::AssetProtected, std::move(change.error()));
            }
            auto replaced = ReadReplaced(fileSystem, change->file, names.kind, names.sprite.has_value());
            if (!replaced) {
                return std::unexpected(std::move(replaced.error()));
            }
            plan.target = std::move(change->file);
            plan.replaced = std::move(*replaced);
        } else {
            std::expected<Path, String> target = FindAssetWriteTarget(fileSystem, path);
            if (!target) {
                return Refuse(AssetImportCode::ImportFailed, std::move(target.error()));
            }
            plan.target = std::move(*target);
        }
        plan.path = std::move(path);
        plan.kind = names.kind;
        plan.sprite = std::move(names.sprite);
        return plan;
    }

    std::expected<ImportFolderListing, AssetImportError> ListImportFolder(StringView folder) {
        ImportFolderListing listing;
        const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView name, FileKind kind) {
            const Path file = Path(folder) / name;
            const Optional<FileInfo> info = GetFileInfo(file.View());
            if (info && info->kind == FileKind::File && IsImportedKind(AssetKindOfName(name))) {
                listing.sources.push_back(String(file.View()));
            } else {
                listing.skipped.push_back(kind == FileKind::Directory ? Format("{}/", name) : String(name));
            }
            return true;
        });
        if (!walked) {
            return Refuse(AssetImportCode::ImportFailed, Format("The folder '{}' could not be listed: {}", ShownClientText(folder), walked.error()));
        }
        if (listing.sources.size() > kMaxImportBatch) {
            return Refuse(AssetImportCode::InvalidParams,
                          Format("The folder '{}' holds {} files to import, over the {} of one call: list them in sources", ShownClientText(folder), listing.sources.size(), kMaxImportBatch));
        }
        eastl::sort(listing.sources.begin(), listing.sources.end());
        eastl::sort(listing.skipped.begin(), listing.skipped.end());
        return listing;
    }

    bool IsHeightMapPicture(StringView source) {
        if (!AsciiText::EqualsIgnoreCase(PathExtension(source), kPngExtension)) {
            return false;
        }
        const auto bytes = ReadImportSource(source);
        return bytes && ConvertToHeightMap(source, {bytes->data(), bytes->size()}).has_value();
    }

    std::expected<AssetImportPlan, AssetImportError> CheckAssetImport(const FileSystem& fileSystem, const AssetImportRequest& request, const TextureLibrary* library) {
        const StringView source = request.source;
        if (!PathIsAbsolute(source)) {
            return Refuse(AssetImportCode::InvalidParams, Format("The source '{}' is not an absolute path of a file on this machine", ShownClientText(source)));
        }

        // Ahead of the kind: a name says nothing of a file that is not there, and a folder has no extension to judge
        if (const auto found = FindSourceFile(source); !found) {
            return std::unexpected(found.error());
        }

        String extension = AsciiText::ToLowerString(PathExtension(source));
        AssetKind kind = AssetKindOfName(source);
        if (!IsImportedKind(kind)) {
            return Refuse(AssetImportCode::UnsupportedAsset, UnsupportedSentence(source, extension, kind));
        }
        const bool converted = request.heightMap && extension == kPngExtension;
        if (converted) {
            kind = AssetKind::HeightMap;
            extension = String(kHeightMapExtension);
        } else if (request.heightMap && kind != AssetKind::HeightMap) {
            return Refuse(AssetImportCode::InvalidParams, Format("'heightMap' turns a 16-bit grayscale {} into a height map, and '{}' is none", kPngExtension, ShownClientText(PathFilename(source))));
        }

        const StringView stem = request.name.empty() ? StringView(PathStem(PathFilename(source))) : StringView(request.name);
        auto names = CheckAssetNames(kind, request.folder, stem, extension, request.sprite, library);
        if (!names) {
            return std::unexpected(std::move(names.error()));
        }

        auto bytes = ReadImportSource(source);
        if (!bytes) {
            return std::unexpected(std::move(bytes.error()));
        }
        std::expected<Judged, AssetImportError> judged = Judged{};
        if (converted) {
            auto map = ConvertToHeightMap(source, {bytes->data(), bytes->size()});
            if (!map) {
                return std::unexpected(std::move(map.error()));
            }
            *bytes = std::move(map->bytes);
            judged = Judged{map->side, map->side};
        } else {
            judged = JudgeContent(kind, Path(source), {bytes->data(), bytes->size()});
        }
        if (!judged) {
            return std::unexpected(judged.error());
        }

        auto plan = PlaceAsset(fileSystem, std::move(*names), library, request.replace);
        if (!plan) {
            return std::unexpected(std::move(plan.error()));
        }
        plan->bytes = std::move(*bytes);
        plan->width = judged->width;
        plan->height = judged->height;
        plan->model = std::move(judged->model);
        return plan;
    }

    std::expected<AssetImported, AssetImportError> WriteAsset(AssetImportPlan plan, const AssetImportServices& services) {
        if (auto written = WriteFileAtomically(plan.target.View(), Span<const uint8_t>(plan.bytes.data(), plan.bytes.size())); !written) {
            return Refuse(AssetImportCode::ImportFailed, Format("'{}' could not be written: {}", ShownClientText(plan.path), written.error()));
        }
        NoteProjectFileWritten(*plan.fileSystem, plan.target);
        if (!plan.replaced) {
            services.evict(plan.path);
            if (plan.kind == AssetKind::HeightMap) {
                services.reloadHeightMap(PoolString::Intern(plan.path));
            }
        }

        AssetImported imported;
        if (plan.sprite) {
            const SpriteEntry entry = AcceptedSpriteEntry(*services.library, PoolString::Intern(*plan.sprite), PoolString::Intern(plan.path), *plan.width, *plan.height);
            const auto stored = StoreSpriteEntry(*services.library, entry, services.saveLibrary);
            if (!stored) {
                String message = Format("The sprite entry '{}' was not saved: {}; the library is as it was", ShownClientText(*plan.sprite), stored.error());
                if (plan.replaced) {
                    const Vector<uint8_t>& old = plan.replaced->oldBytes;
                    if (auto back = WriteFileAtomically(plan.target.View(), Span<const uint8_t>(old.data(), old.size())); back) {
                        message += Format("; the old {} was put back", ShownClientText(plan.path));
                    } else {
                        message += Format("; the old {} could not be put back: {}", plan.target.View(), back.error());
                    }
                    TakeInWritten(services, plan.path, plan.kind);
                } else if (auto removed = RemoveFile(plan.target.View()); removed) {
                    message += Format("; the new file {} was removed", ShownClientText(plan.path));
                } else {
                    message += Format("; the new file {} could not be removed: {}", plan.target.View(), removed.error());
                }
                return Refuse(AssetImportCode::ImportFailed, std::move(message));
            }
            imported.savedLibrary = *stored;
        }

        imported.written.push_back(plan.path);
        imported.replaced = plan.replaced.has_value();
        if (plan.replaced) {
            FollowReplacement(plan, services, imported);
        }
        if (imported.savedLibrary) {
            imported.written.push_back(String(kTextureLibraryFile));
        }
        imported.bytes = plan.bytes.size();
        imported.path = std::move(plan.path);
        imported.kind = plan.kind;
        imported.width = plan.width;
        imported.height = plan.height;
        imported.sprite = std::move(plan.sprite);
        imported.model = std::move(plan.model);
        return imported;
    }

    std::expected<AssetImported, AssetImportError> ImportAsset(const FileSystem& fileSystem, const AssetImportRequest& request, const AssetImportServices& services) {
        auto plan = CheckAssetImport(fileSystem, request, services.library);
        if (!plan) {
            return std::unexpected(std::move(plan.error()));
        }
        return WriteAsset(std::move(*plan), services);
    }

}  // namespace BECore

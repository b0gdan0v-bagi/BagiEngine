#include "TextureFolderCook.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Utils/AsciiText.h>
#include <CoreSDL/CookedTexture.h>
#include <CoreSDL/ImageFile.h>
#include <EASTL/sort.h>
#include <TextureCook/EnvironmentCook.h>
#include <TextureCook/TextureEncoder.h>

namespace BECore {

    namespace {

        constexpr StringView kAssetsFolder = "assets";
        constexpr StringView kLibraryFile = "config/TextureLibrary.xml";
        constexpr StringView kCookedExtension = ".ktx2";
        constexpr StringView kForceFlag = "--force";
        constexpr StringView kUsage = "usage: BagiTextureCook <root> [<root>...] [--force]";

        using Report = FunctionRef<void(const TextureCookFile&)>;

        bool IsPictureName(StringView name) {
            return IsImageFileExtension(AsciiText::ToLowerString(PathExtension(name)));
        }

        bool IsFolder(StringView path) {
            const auto info = GetFileInfo(path);
            return info && info->kind == FileKind::Directory;
        }

        /// The library of the highest root that has one; none leaves it empty
        std::expected<void, String> LoadLibrary(const Vector<String>& roots, TextureLibrary& library) {
            for (size_t i = roots.size(); i > 0; --i) {
                const Path file = Path(roots[i - 1]) / kLibraryFile;
                if (!GetFileInfo(file)) {
                    continue;
                }
                XmlDeserializer deserializer;
                if (!deserializer.LoadFromFile(file)) {
                    return std::unexpected(Format("cannot read {}", file.View()));
                }
                library.Load(deserializer);
                break;
            }
            return {};
        }

        /// What stands where the cooked file of a picture goes
        struct CookedPlace {
            String path;
            Vector<uint8_t> bytes;
            bool taken = false;  ///< something is there
            bool own = false;    ///< it is a file of the cook

            explicit CookedPlace(String cookedPath) : path(std::move(cookedPath)) {
                if (!GetFileInfo(path)) {
                    return;
                }
                taken = true;
                if (auto read = ReadFileBytes(path)) {
                    bytes = std::move(*read);
                    own = HasCookedSourceKey({bytes.data(), bytes.size()});
                }
            }
        };

        void RemoveOwn(const CookedPlace& place, StringView reason, Report report) {
            if (!place.own) {
                return;
            }
            if (const auto removed = RemoveFile(place.path); !removed) {
                report({TextureCookAction::Failed, place.path, removed.error()});
                return;
            }
            report({TextureCookAction::Removed, place.path, reason});
        }

        /// A picture that stays as it is: says why, and a cooked file of an earlier run goes
        void KeepRgba8(StringView picture, const CookedPlace& place, StringView reason, Report report) {
            report({TextureCookAction::KeptRgba8, picture, reason});
            RemoveOwn(place, reason, report);
        }

        void CookPicture(const String& picture, PoolString libraryPath, const TextureLibrary& library, bool force, Report report) {
            const auto fail = [&](StringView reason) { report({TextureCookAction::Failed, picture, reason}); };

            CookedPlace place(CookedTexturePath(picture));
            if (!library.CompressFor(libraryPath)) {
                KeepRgba8(picture, place, "a sprite of the file says compress=\"false\"", report);
                return;
            }

            const auto source = ReadFileBytes(picture);
            if (!source) {
                fail(source.error());
                return;
            }
            const TextureMips mips = library.MipsFor(libraryPath);
            const String key = CookedSourceKey({source->data(), source->size()}, mips);
            if (!force && place.own) {
                // A damaged file does not open and is cooked again
                if (const auto cooked = CookedTexture::Open(place.bytes); cooked && cooked->GetSourceKey() == StringView{key}) {
                    report({TextureCookAction::UpToDate, picture, {}});
                    return;
                }
            }

            const auto image = ReadImageFile(Path(picture));
            if (!image) {
                fail(image.error());
                return;
            }
            // WebGL and Direct3D take a block texture only with sides of whole blocks
            if (image->width % BlockImage::kBlockSide != 0 || image->height % BlockImage::kBlockSide != 0) {
                KeepRgba8(picture, place, Format("{}x{}: a side is no multiple of {}", image->width, image->height, BlockImage::kBlockSide), report);
                return;
            }
            if (place.taken && !place.own) {
                fail(Format("{} is not a file of the cook and is left as it is: remove it", place.path));
                return;
            }

            const MipChain chain(image->pixels.data(), image->width, image->height, mips);
            const auto file = EncodeCookedTexture(*image, chain, key);
            if (!file) {
                fail(file.error());
                return;
            }
            // Through a temporary file, so a run that is stopped leaves no half of one; no disk sync, the cook can be run again
            if (const auto written = WriteFileAtomically(place.path, Span<const uint8_t>{file->data(), file->size()}, WriteDurability::Flushed); !written) {
                fail(written.error());
                return;
            }
            report({TextureCookAction::Cooked, picture, {}});
        }

        std::expected<void, String> CookRoot(const String& root, const TextureLibrary& library, bool force, Report report) {
            const Path assets = Path(root) / kAssetsFolder;
            if (!IsFolder(assets)) {
                return {};
            }
            Vector<String> names;
            const auto walked = WalkDirectory(assets, WalkMode::Tree, [&names](StringView relativePath, FileKind kind) {
                if (kind == FileKind::File) {
                    names.emplace_back(relativePath.data(), relativePath.size());
                }
                return true;
            });
            if (!walked) {
                return std::unexpected(walked.error());
            }
            // The order of a folder is the system's
            eastl::sort(names.begin(), names.end());

            for (const String& name : names) {
                if (IsPictureName(name)) {
                    const String picture((assets / name).View());
                    CookPicture(picture, PoolString::Intern(Format("{}/{}", kAssetsFolder, name)), library, force, report);
                }
            }

            // The cooked files whose picture is gone; only a name the cook makes, and only a file of its own
            for (const String& name : names) {
                const StringView view{name.data(), name.size()};
                if (!view.ends_with(kCookedExtension)) {
                    continue;
                }
                const StringView pictureName = view.substr(0, view.size() - kCookedExtension.size());
                if (IsPictureName(pictureName) && !eastl::binary_search(names.begin(), names.end(), String(pictureName.data(), pictureName.size()))) {
                    RemoveOwn(CookedPlace(String((assets / name).View())), "its picture is gone", report);
                }
            }

            CookEnvironments(assets, names, force, report);
            return {};
        }

    }  // namespace

    std::expected<void, String> CookTextureFolders(const TextureCookRequest& request, Report report) {
        for (const String& root : request.roots) {
            if (!IsFolder(root)) {
                return std::unexpected(Format("'{}' is no folder", root));
            }
        }
        TextureLibrary library;
        if (auto loaded = LoadLibrary(request.roots, library); !loaded) {
            return loaded;
        }
        for (const String& root : request.roots) {
            if (auto cooked = CookRoot(root, library, request.force, report); !cooked) {
                return cooked;
            }
        }
        return {};
    }

    int32_t RunTextureCook(Span<const String> arguments, FunctionRef<void(StringView line, bool isError)> print) {
        TextureCookRequest request;
        for (const String& argument : arguments) {
            if (StringView{argument.data(), argument.size()} == kForceFlag) {
                request.force = true;
            } else if (argument.empty() || argument.front() == '-') {
                print(Format("unknown argument '{}'", argument), true);
                print(kUsage, true);
                return kTextureCookBadArguments;
            } else {
                request.roots.push_back(argument);
            }
        }
        if (request.roots.empty()) {
            print(kUsage, true);
            return kTextureCookBadArguments;
        }

        Array<uint32_t, EnumUtils<TextureCookAction>::Values().size()> counts{};
        const auto cooked = CookTextureFolders(request, [&](const TextureCookFile& file) {
            ++counts[static_cast<size_t>(file.action)];
            const String line = file.reason.empty() ? Format("{} {}", file.action, file.path) : Format("{} {}: {}", file.action, file.path, file.reason);
            print(line, file.action == TextureCookAction::Failed);
        });
        if (!cooked) {
            print(cooked.error(), true);
            return kTextureCookBadArguments;
        }
        const auto count = [&counts](TextureCookAction action) { return counts[static_cast<size_t>(action)]; };
        print(Format("{} cooked, {} up to date, {} stay RGBA8, {} removed, {} failed", count(TextureCookAction::Cooked), count(TextureCookAction::UpToDate), count(TextureCookAction::KeptRgba8),
                     count(TextureCookAction::Removed), count(TextureCookAction::Failed)),
              false);
        return count(TextureCookAction::Failed) == 0 ? kTextureCookOk : kTextureCookFailed;
    }

}  // namespace BECore

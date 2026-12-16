#include "EnvironmentCook.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/Renderer/Environment/EnvironmentBake.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/RadianceImage.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Utils/AsciiText.h>
#include <CoreSDL/ImageFile.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kHdrExtension = ".hdr";
        constexpr StringView kSkyboxSuffix = ".skybox.xml";
        constexpr StringView kCookedExtension = ".env";
        constexpr StringView kSkyboxElement = "skybox";
        /// The attributes of `<skybox>` in the order of `EnvironmentSourceFromCube()`: +X, -X, +Y, -Y, +Z, -Z
        constexpr Array<StringView, kCubeFaceCount> kFaceAttributes = {"px", "nx", "py", "ny", "pz", "nz"};

        /// A source is decoded to floats, so its side is bounded by memory: an 8192 x 4096 sky is 400 MB of them, a 2048 cube face 50 MB
        constexpr uint32_t kMaxSkyWidth = 8192;
        constexpr uint32_t kMaxFaceSide = 2048;

        using Report = FunctionRef<void(const TextureCookFile&)>;

        bool HasSuffix(StringView name, StringView suffix) {
            const String lower = AsciiText::ToLowerString(name);
            return StringView(lower.data(), lower.size()).ends_with(suffix);
        }

        Span<const uint8_t> View(const Vector<uint8_t>& bytes) {
            return {bytes.data(), bytes.size()};
        }

        /// The files a source reads, in the order of its key: the source itself, then for a skybox its six faces
        struct SourceFiles {
            Vector<String> paths;
            Vector<Vector<uint8_t>> bytes;

            std::expected<void, String> Add(String path) {
                auto read = ReadFileBytes(path);
                if (!read) {
                    return std::unexpected(Format("{}: {}", path, read.error()));
                }
                paths.push_back(std::move(path));
                bytes.push_back(std::move(*read));
                return {};
            }
        };

        /// A face path is relative to the skybox file and stays below it: a path that leaves the folder would not follow the content
        bool IsPlainRelativePath(StringView path) {
            if (path.empty() || PathIsAbsolute(path)) {
                return false;
            }
            size_t begin = 0;
            while (begin <= path.size()) {
                size_t end = begin;
                while (end < path.size() && !PathIsSeparator(path[end]) && path[end] != '\\') {
                    ++end;
                }
                if (path.substr(begin, end - begin) == "..") {
                    return false;
                }
                begin = end + 1;
            }
            return true;
        }

        std::expected<SourceFiles, String> ReadSourceFiles(const String& source, bool isSkybox) {
            SourceFiles files;
            if (auto added = files.Add(source); !added) {
                return std::unexpected(added.error());
            }
            if (!isSkybox) {
                return files;
            }
            XmlDocument document;
            const Vector<uint8_t>& xml = files.bytes.front();
            if (!document.LoadFromString(StringView(reinterpret_cast<const char*>(xml.data()), xml.size())) || document.GetRoot().Name() != kSkyboxElement) {
                return std::unexpected(Format("{}: not a <{}> element", source, kSkyboxElement));
            }
            const Path folder = Path(source).Parent();
            for (const StringView attribute : kFaceAttributes) {
                const Optional<StringView> name = document.GetRoot().GetAttribute(attribute);
                if (!name) {
                    return std::unexpected(Format("{}: the face '{}' is missing", source, attribute));
                }
                if (!IsPlainRelativePath(*name)) {
                    return std::unexpected(Format("{}: the face '{}' names '{}': a path must be relative to the file and stay below it", source, attribute, *name));
                }
                if (auto added = files.Add(String((folder / *name).View())); !added) {
                    return std::unexpected(Format("the face '{}' of {}: {}", attribute, source, added.error()));
                }
            }
            return files;
        }

        /// A face or a sky from the bytes of its file, linear: a `.hdr` as it is, a PNG or JPEG as sRGB colour
        std::expected<EnvironmentSource, String> DecodeSource(const String& path, const Vector<uint8_t>& bytes, uint32_t maxSide) {
            if (HasSuffix(path, kHdrExtension)) {
                auto radiance = ReadRadianceImage(View(bytes), maxSide);
                if (!radiance) {
                    return std::unexpected(radiance.error());
                }
                return EnvironmentSource{radiance->width, radiance->height, std::move(radiance->texels)};
            }
            const auto picture = DecodePngOrJpegImage(View(bytes), maxSide);
            if (!picture) {
                return std::unexpected(picture.error());
            }
            const Array<float, kSrgbByteValues> toLinear = MakeSrgbToLinearTable();
            EnvironmentSource source{picture->width, picture->height, {}};
            source.texels.reserve(static_cast<size_t>(picture->width) * picture->height);
            for (size_t i = 0; i + kBytesPerPixel <= picture->rgba.size(); i += kBytesPerPixel) {
                source.texels.push_back({toLinear[picture->rgba[i]], toLinear[picture->rgba[i + 1]], toLinear[picture->rgba[i + 2]]});
            }
            return source;
        }

        std::expected<EnvironmentSource, String> MakeSource(const SourceFiles& files, bool isSkybox) {
            if (!isSkybox) {
                return DecodeSource(files.paths.front(), files.bytes.front(), kMaxSkyWidth);
            }
            Array<EnvironmentSource, kCubeFaceCount> faces;
            for (size_t i = 0; i < kCubeFaceCount; ++i) {
                auto face = DecodeSource(files.paths[i + 1], files.bytes[i + 1], kMaxFaceSide);
                if (!face) {
                    return std::unexpected(Format("the face '{}' ({}): {}", kFaceAttributes[i], files.paths[i + 1], face.error()));
                }
                faces[i] = std::move(*face);
                if (faces[i].width != faces[0].width || faces[i].height != faces[0].height) {
                    return std::unexpected(Format("the face '{}' ({}) is {} x {}, '{}' is {} x {}: the six faces must be squares of one size", kFaceAttributes[i], files.paths[i + 1], faces[i].width,
                                                  faces[i].height, kFaceAttributes[0], faces[0].width, faces[0].height));
                }
            }
            return EnvironmentSourceFromCube(Span<const EnvironmentSource, kCubeFaceCount>(faces.data(), kCubeFaceCount));
        }

        /// What stands where the cooked file of a source goes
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
                    own = HasEnvironmentSourceKey(View(bytes));
                }
            }
        };

        /// The data of a source: the bake with the default limits, but with no more levels than a small sky has
        std::expected<EnvironmentData, String> BakeSource(const EnvironmentSource& source) {
            BakeOptions options;
            const uint32_t width = std::min(source.width, options.maxWidth);
            options.levels = std::min(options.levels, HdrImageMaxLevels(width, width / 2));
            return BakeEnvironment(source, options);
        }

        void CookSource(const String& source, bool force, Report report) {
            const auto fail = [&](StringView reason) { report({TextureCookAction::Failed, source, reason}); };
            const bool isSkybox = HasSuffix(source, kSkyboxSuffix);

            const auto files = ReadSourceFiles(source, isSkybox);
            if (!files) {
                fail(files.error());
                return;
            }
            Vector<Span<const uint8_t>> views;
            for (const Vector<uint8_t>& bytes : files->bytes) {
                views.push_back(View(bytes));
            }
            const String key = EnvironmentSourceKey({views.data(), views.size()});

            const CookedPlace place(CookedEnvironmentPath(source));
            if (place.taken && !place.own) {
                fail(Format("{} is not a file of the cook and is left as it is: remove it", place.path));
                return;
            }
            if (!force && place.own) {
                // A damaged file does not read and is cooked again
                const Optional<String> stored = ReadEnvironmentSourceKey(View(place.bytes));
                if (stored && *stored == key && ReadEnvironmentFile(View(place.bytes))) {
                    report({TextureCookAction::UpToDate, source, {}});
                    return;
                }
            }

            const auto image = MakeSource(*files, isSkybox);
            if (!image) {
                fail(image.error());
                return;
            }
            const auto data = BakeSource(*image);
            if (!data) {
                fail(data.error());
                return;
            }
            const Vector<uint8_t> file = WriteEnvironmentFile(*data, key);
            if (const auto written = WriteFileAtomically(place.path, View(file), WriteDurability::Flushed); !written) {
                fail(written.error());
                return;
            }
            report({TextureCookAction::Cooked, source, {}});
        }

    }  // namespace

    bool IsEnvironmentSourceName(StringView name) {
        return HasSuffix(name, kHdrExtension) || HasSuffix(name, kSkyboxSuffix);
    }

    void CookEnvironments(const Path& assets, const Vector<String>& names, bool force, Report report) {
        for (const String& name : names) {
            if (IsEnvironmentSourceName(name)) {
                CookSource(String((assets / name).View()), force, report);
            }
        }

        // The cooked files whose source is gone; only a name the cook makes, and only a file of its own
        for (const String& name : names) {
            const StringView view{name.data(), name.size()};
            if (!view.ends_with(kCookedExtension)) {
                continue;
            }
            const StringView sourceName = view.substr(0, view.size() - kCookedExtension.size());
            if (!IsEnvironmentSourceName(sourceName) || eastl::binary_search(names.begin(), names.end(), String(sourceName.data(), sourceName.size()))) {
                continue;
            }
            const CookedPlace place(String((assets / name).View()));
            if (!place.own) {
                continue;
            }
            if (const auto removed = RemoveFile(place.path); !removed) {
                report({TextureCookAction::Failed, place.path, removed.error()});
            } else {
                report({TextureCookAction::Removed, place.path, "its source is gone"});
            }
        }
    }

}  // namespace BECore

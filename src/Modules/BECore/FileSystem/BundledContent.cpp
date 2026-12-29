#include "BundledContent.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>

#if defined(PLATFORM_ANDROID)
#include <SDL3/SDL_system.h>
#endif

namespace BECore {

    namespace {

        bool IsSafeRelativePath(StringView path) {
            // Stricter than `PathIsConfined`: one spelling of a name, which reads alike on every platform
            if (!PathIsConfined(path) || path.back() == '/' || path.find('\\') != StringView::npos || path.find(':') != StringView::npos) {
                return false;
            }
            size_t start = 0;
            while (start < path.size()) {
                const size_t end = std::min(path.find('/', start), path.size());
                if (path.substr(start, end - start) == ".") {
                    return false;
                }
                start = end + 1;
            }
            return true;
        }

        StringView WithoutCarriageReturn(StringView line) {
            return !line.empty() && line.back() == '\r' ? line.substr(0, line.size() - 1) : line;
        }

    }  // namespace

    std::expected<BundleIndex, String> ParseBundleIndex(StringView text) {
        BundleIndex index;
        bool first = true;
        TextReader lines(text);
        while (const Optional<StringView> read = lines.ReadLine()) {
            // `ReadLine` keeps the '\r' of a last line without '\n'
            const StringView line = WithoutCarriageReturn(*read);
            if (first) {
                first = false;
                if (line.empty()) {
                    return std::unexpected(String("The bundle index has no stamp on its first line"));
                }
                index.stamp = String(line);
                continue;
            }
            if (line.empty()) {
                continue;
            }
            if (!IsSafeRelativePath(line)) {
                return std::unexpected(Format("The bundle index names '{}', which is not a relative path inside the bundle", line));
            }
            index.files.emplace_back(line);
        }
        if (first) {
            return std::unexpected(String("The bundle index is empty"));
        }
        return index;
    }

    std::expected<void, String> UnpackBundle(const Path& source, const Path& destination) {
        if (source == destination) {
            return std::unexpected(Format("The bundle cannot be unpacked onto its own source '{}'", source.View()));
        }
        const auto sourceIndexText = ReadTextFile((source / BundleLayout::kIndexFile).View());
        if (!sourceIndexText) {
            return std::unexpected(sourceIndexText.error());
        }
        const auto sourceIndex = ParseBundleIndex(*sourceIndexText);
        if (!sourceIndex) {
            return std::unexpected(sourceIndex.error());
        }

        const Path destinationIndexFile = destination / BundleLayout::kIndexFile;
        if (const auto copiedIndexText = ReadTextFile(destinationIndexFile.View()); copiedIndexText && *copiedIndexText == *sourceIndexText) {
            return {};
        }

        // A copy of another build may hold files this one dropped, which the content layers would still see
        if (GetFileInfo(destination.View())) {
            if (auto removed = RemoveTree(destination.View()); !removed) {
                return std::unexpected(removed.error());
            }
        }
        for (const String& file : sourceIndex->files) {
            const Path target = destination / StringView(file);
            if (auto created = CreateDirectories(target.Parent().View()); !created) {
                return std::unexpected(created.error());
            }
            const auto bytes = ReadFileBytes((source / StringView(file)).View());
            if (!bytes) {
                return std::unexpected(bytes.error());
            }
            if (auto written = WriteFileAtomically(target.View(), Span<const uint8_t>(bytes->data(), bytes->size())); !written) {
                return std::unexpected(written.error());
            }
        }
        if (auto created = CreateDirectories(destination.View()); !created) {
            return std::unexpected(created.error());
        }
        if (auto written = WriteFileAtomically(destinationIndexFile.View(), StringView(*sourceIndexText)); !written) {
            return std::unexpected(written.error());
        }
        return {};
    }

    Path BundleUnpackFolder(const Path& storage) {
        return storage / BundleLayout::kUnpackedFolder;
    }

    std::expected<Path, String> UnpackBundleIntoStorage(const Path& source, const Path& storage) {
        const Path legacy = storage / BundleLayout::kFolder;
        if (GetFileInfo(legacy.View())) {
            if (auto removed = RemoveTree(legacy.View()); !removed) {
                return std::unexpected(removed.error());
            }
        }
        Path unpacked = BundleUnpackFolder(storage);
        if (auto result = UnpackBundle(source, unpacked); !result) {
            return std::unexpected(result.error());
        }
        return unpacked;
    }

    Path MobileAppStorage() {
#if defined(PLATFORM_ANDROID)
        const char* storage = SDL_GetAndroidInternalStoragePath();  // owned by SDL
        return storage != nullptr ? Path(storage) : Path();
#else
        return Path();
#endif
    }

}  // namespace BECore

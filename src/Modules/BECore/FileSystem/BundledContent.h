#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The names of the content a mobile app carries in its package (an APK's assets). Android lets an app open such a file but not
    /// list a folder or ask a file's size, so the bundle names its files in an index and is unpacked into the app's own storage before
    /// the engine reads it. `tools/mobile/android_apk.py` writes `kFolder` and `kIndexFile`; the unpacked copy has a name of its own
    struct BundleLayout {
        static constexpr StringView kFolder = "bagi";               // the bundle's folder in the package, which holds a package layout
        static constexpr StringView kIndexFile = "bagi-files.txt";  // in that folder
        // The copy in the app's storage. It must not be called `kFolder`: SDL's `SDL_IOFromFile` on Android opens a relative path in
        // the internal storage first and in the assets only when that fails (external/SDL/src/io/SDL_iostream.c), so a copy named like
        // the source would be read as the source and no update of the APK would ever be unpacked
        static constexpr StringView kUnpackedFolder = "bagi-unpacked";
        static constexpr StringView kEditLayerFolder = "bagi-edits";  // in the app's storage: what the editor on a phone saves
    };

    /// The index of a bundle: the first line is the stamp of its content (a new build of other content has another), every further line
    /// a file path relative to the bundle folder, with `/` between the names
    struct BundleIndex {
        String stamp;
        Vector<String> files;
    };

    /// Reads an index. Refuses an empty stamp, an empty, absolute or escaping (`..`) path and a backslash, so no line of it names a
    /// file outside the destination
    [[nodiscard]] std::expected<BundleIndex, String> ParseBundleIndex(StringView text);

    /// Copies the bundle in @p source into @p destination, unless the index there is the same as the source's: the first start of a
    /// build unpacks, the next ones read the copy. An older copy is removed first, and the index is written last, so an unpack cut
    /// short by the system is done again at the next start. @p source is read through `File`: on Android a relative path is an asset
    /// only while the app's storage holds no such path (see `BundleLayout::kUnpackedFolder`). A @p destination spelled as @p source is an
    /// error: there is no copy to make, and the equal indexes would pass for one
    [[nodiscard]] std::expected<void, String> UnpackBundle(const Path& source, const Path& destination);

    /// Where the bundle is unpacked in @p storage: never the folder the package's bundle has (`BundleLayout::kFolder`)
    [[nodiscard]] Path BundleUnpackFolder(const Path& storage);

    /// What an app does at the start: removes the bundle folder of an older engine from @p storage (it unpacked there, and a relative
    /// read of the source would find that copy before the package), then unpacks @p source into `BundleUnpackFolder(storage)` and
    /// returns that folder. One function so that no caller can do the second step without the first
    [[nodiscard]] std::expected<Path, String> UnpackBundleIntoStorage(const Path& source, const Path& storage);

    /// The app's own writable folder on a phone (Android: the internal storage SDL reports); empty elsewhere and when the system cannot say
    [[nodiscard]] Path MobileAppStorage();

}  // namespace BECore

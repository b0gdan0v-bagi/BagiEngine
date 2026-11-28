#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The names of the content a mobile app carries in its package (an APK's assets). Android lets an app open such a file but not
    /// list a folder or ask a file's size, so the bundle names its files in an index and is unpacked into the app's own storage before
    /// the engine reads it. `tools/mobile/android_apk.py` writes the same names
    struct BundleLayout {
        static constexpr StringView kFolder = "bagi";               // the bundle's folder in the package, which holds a package layout
        static constexpr StringView kIndexFile = "bagi-files.txt";  // in that folder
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
    [[nodiscard]] std::expected<void, String> UnpackBundle(const Path& source, const Path& destination);

    /// The app's own writable folder on a phone (Android: the internal storage SDL reports); empty elsewhere and when the system cannot say
    [[nodiscard]] Path MobileAppStorage();

}  // namespace BECore

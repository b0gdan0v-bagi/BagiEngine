#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {
    class FileSystem;
}  // namespace BECore

namespace BECore::Demo {

    /// The map BagiDemo's editor edits: rows of tiles, all of one width. Its file is those rows, one line each
    struct DemoMap {
        static constexpr char kEmpty = '.';
        static constexpr char kWall = '#';
        static constexpr char kWater = '~';
        /// A file with a longer side is refused, so a broken one cannot make the panel huge
        static constexpr size_t kMaxSide = 64;

        [[nodiscard]] size_t GetHeight() const {
            return width > 0 ? tiles.size() / width : 0;
        }

        size_t width = 0;
        String tiles;  ///< row after row
    };

    /// The map a new document starts with: empty tiles
    [[nodiscard]] DemoMap MakeEmptyDemoMap();

    /// `[a-z0-9_]` only, so a name never leaves `assets/maps/`
    [[nodiscard]] bool IsDemoMapName(StringView name);

    /// The virtual path of the map @p name, which `IsDemoMapName` accepts
    [[nodiscard]] String DemoMapPath(StringView name);

    /// An error for a text that is no map: no row, rows of different widths, a side over `DemoMap::kMaxSide` or a character that is no tile
    [[nodiscard]] std::expected<DemoMap, String> ParseDemoMap(StringView text);

    [[nodiscard]] String FormatDemoMap(const DemoMap& map);

    /// The names of the maps in every layer of `assets/`, sorted
    [[nodiscard]] Vector<String> ListDemoMaps(const FileSystem& files);

    [[nodiscard]] std::expected<DemoMap, String> LoadDemoMap(const FileSystem& files, StringView name);

    /// Writes where an edit of content goes (`FileSystem::WriteTarget`): the old file stays whole when this fails
    [[nodiscard]] std::expected<void, String> SaveDemoMap(const FileSystem& files, StringView name, const DemoMap& map);

}  // namespace BECore::Demo

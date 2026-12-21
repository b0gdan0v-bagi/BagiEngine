#include "DemoMap.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>

namespace BECore::Demo {

    namespace {

        constexpr StringView kFolder = "assets/maps/";
        constexpr StringView kExtension = ".txt";
        constexpr size_t kMaxNameLength = 64;
        constexpr size_t kNewWidth = 12;
        constexpr size_t kNewHeight = 8;
        /// The share of the target the grid takes along the side that limits it, which leaves a margin around the map
        constexpr float kFitShare = 0.9f;
        /// Room for the largest map with two-byte line ends
        constexpr size_t kMaxFileBytes = DemoMap::kMaxSide * (DemoMap::kMaxSide + 2);

        bool IsTile(char tile) {
            return tile == DemoMap::kEmpty || tile == DemoMap::kWall || tile == DemoMap::kWater;
        }

    }  // namespace

    Vec2 DemoMapFit::ToTiles(Vec2 point) const {
        // Outside every grid, so a map that is not shown is never hit
        return tileSize > 0.0f ? (point - origin) * (1.0f / tileSize) : Vec2{-1.0f, -1.0f};
    }

    DemoMapFit FitDemoMap(const DemoMap& map, Vec2 targetSize) {
        DemoMapFit fit;
        if (map.width == 0 || map.GetHeight() == 0 || targetSize.x <= 0.0f || targetSize.y <= 0.0f) {
            return fit;
        }
        const Vec2 grid{static_cast<float>(map.width), static_cast<float>(map.GetHeight())};
        fit.tileSize = std::min(targetSize.x / grid.x, targetSize.y / grid.y) * kFitShare;
        fit.origin = (targetSize - grid * fit.tileSize) * 0.5f;
        return fit;
    }

    Optional<size_t> FindDemoTile(const DemoMap& map, Vec2 point) {
        const bool inside = point.x >= 0.0f && point.y >= 0.0f && point.x < static_cast<float>(map.width) && point.y < static_cast<float>(map.GetHeight());
        if (!inside) {
            return {};
        }
        return static_cast<size_t>(point.y) * map.width + static_cast<size_t>(point.x);
    }

    DemoMap MakeEmptyDemoMap() {
        DemoMap map;
        map.width = kNewWidth;
        map.tiles.assign(kNewWidth * kNewHeight, DemoMap::kEmpty);
        return map;
    }

    bool IsDemoMapName(StringView name) {
        if (name.empty() || name.size() > kMaxNameLength) {
            return false;
        }
        for (const char symbol : name) {
            if ((symbol < 'a' || symbol > 'z') && (symbol < '0' || symbol > '9') && symbol != '_') {
                return false;
            }
        }
        return true;
    }

    String DemoMapPath(StringView name) {
        return Format("{}{}{}", kFolder, name, kExtension);
    }

    std::expected<DemoMap, String> ParseDemoMap(StringView text) {
        DemoMap map;
        TextReader reader(text);
        size_t height = 0;
        while (const Optional<StringView> row = reader.ReadLine()) {
            ++height;
            if (height == 1) {
                map.width = row->size();
            }
            if (row->empty() || row->size() != map.width) {
                return std::unexpected(Format("Line {} is not as wide as the first one", height));
            }
            if (map.width > DemoMap::kMaxSide || height > DemoMap::kMaxSide) {
                return std::unexpected(Format("A map is {} tiles a side at most", DemoMap::kMaxSide));
            }
            for (const char tile : *row) {
                if (!IsTile(tile)) {
                    return std::unexpected(Format("Line {} holds a character that is no tile", height));
                }
            }
            map.tiles.append(row->data(), row->size());
        }
        if (height == 0) {
            return std::unexpected(String("The map has no row"));
        }
        return map;
    }

    String FormatDemoMap(const DemoMap& map) {
        String text;
        text.reserve(map.tiles.size() + map.GetHeight());
        for (size_t row = 0; row < map.GetHeight(); ++row) {
            text.append(map.tiles.data() + row * map.width, map.width);
            text.push_back('\n');
        }
        return text;
    }

    Vector<String> ListDemoMaps(const FileSystem& files) {
        Vector<String> names;
        const StringView extensions[] = {kExtension};
        for (const PoolString file : files.EnumerateFiles(MountPoints::assets, extensions)) {
            const StringView path = file.ToStringView();
            const StringView name = PathStem(path);
            // Only a file right in the folder, under the very path a load of the name opens
            if (IsDemoMapName(name) && path == StringView(DemoMapPath(name))) {
                names.emplace_back(name.data(), name.size());
            }
        }
        return names;
    }

    std::expected<DemoMap, String> LoadDemoMap(const FileSystem& files, StringView name) {
        if (!IsDemoMapName(name)) {
            return std::unexpected(Format("'{}' is no map name: a-z, 0-9 and _", name));
        }
        const Path file = files.ResolvePath(DemoMapPath(name));
        if (file.Empty()) {
            return std::unexpected(Format("There is no map '{}'", name));
        }
        const std::expected<String, String> text = ReadTextFile(file, kMaxFileBytes);
        if (!text) {
            return std::unexpected(text.error());
        }
        std::expected<DemoMap, String> map = ParseDemoMap(*text);
        if (!map) {
            return std::unexpected(Format("{}: {}", DemoMapPath(name), map.error()));
        }
        return map;
    }

    std::expected<void, String> SaveDemoMap(const FileSystem& files, StringView name, const DemoMap& map) {
        if (!IsDemoMapName(name)) {
            return std::unexpected(Format("'{}' is no map name: a-z, 0-9 and _", name));
        }
        const String path = DemoMapPath(name);
        Path file = files.ResolvePath(path);
        if (file.Empty()) {
            file = files.PathInTopLayer(path);
        }
        if (file.Empty()) {
            return std::unexpected(Format("No folder takes {}", path));
        }
        return WriteFileAtomically(files.WriteTarget(file), StringView(FormatDemoMap(map)));
    }

}  // namespace BECore::Demo

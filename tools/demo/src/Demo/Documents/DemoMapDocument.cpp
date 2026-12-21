#include "DemoMapDocument.h"

#if BE_WITH_EDITOR

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <Generated/DemoMapDocument.gen.hpp>

namespace BECore::Demo {

    namespace {

        struct DemoTile {
            StringView name;
            char tile;
        };

        constexpr DemoTile kTiles[] = {{"empty", DemoMap::kEmpty}, {"wall", DemoMap::kWall}, {"water", DemoMap::kWater}};

        constexpr StringView kPanels[] = {"DemoMapPanel"};

    }  // namespace

    class DemoMapDocument::TilesCommand : public IEditCommand {
    public:
        TilesCommand(String before, String after) : before(std::move(before)), after(std::move(after)) {}

        String before;
        String after;
    };

    DemoMapDocument::DemoMapDocument() : DemoMapDocument(CoreManager::GetFileSystem()) {}

    DemoMapDocument::DemoMapDocument(const FileSystem& files) : _files(files) {}

    PoolString DemoMapDocument::GetKind() const {
        return "demomap"_intern;
    }

    StringView DemoMapDocument::GetTitle() const {
        return "Demo Map";
    }

    Vector<String> DemoMapDocument::ListNames() const {
        return ListDemoMaps(_files);
    }

    void DemoMapDocument::DeclareCommands(Vector<AppDocumentCommand>& commands) {
        AppDocumentCommand& brush = commands.emplace_back();
        brush.name = "brush";
        brush.title = "Map Brush";
        brush.argument = "the tile to paint with: empty, wall or water";
        brush.run = [this](StringView argument) { return SetBrush(argument); };

        AppDocumentCommand& fill = commands.emplace_back();
        fill.name = "fill";
        fill.title = "Fill Map";
        fill.run = [this](StringView) { return Fill("Fill", _brush); };

        AppDocumentCommand& clear = commands.emplace_back();
        clear.name = "clear";
        clear.title = "Clear Map";
        clear.run = [this](StringView) { return Fill("Clear", DemoMap::kEmpty); };
    }

    Span<const StringView> DemoMapDocument::GetPanelAssets() const {
        return kPanels;
    }

    AppDocumentResult DemoMapDocument::New(StringView name) {
        if (!IsDemoMapName(name)) {
            return std::unexpected(Format("'{}' is no map name: a-z, 0-9 and _", name));
        }
        if (!_files.ResolvePath(DemoMapPath(name)).Empty()) {
            return std::unexpected(Format("A map '{}' is there already", name));
        }
        Take(name, MakeEmptyDemoMap());
        // No file holds it yet, so closing it asks
        _history.ForgetSavedPoint();
        return {};
    }

    AppDocumentResult DemoMapDocument::Open(StringView name) {
        std::expected<DemoMap, String> map = LoadDemoMap(_files, name);
        if (!map) {
            return std::unexpected(std::move(map.error()));
        }
        Take(name, std::move(*map));
        return {};
    }

    AppDocumentResult DemoMapDocument::Save() {
        if (const std::expected<void, String> saved = SaveDemoMap(_files, _name, _map); !saved) {
            return std::unexpected(saved.error());
        }
        _history.MarkSaved();
        ++_revision;
        return {};
    }

    void DemoMapDocument::Close() {
        Take({}, {});
    }

    EditResult DemoMapDocument::JumpTo(size_t position) {
        if (!TakesSteps()) {
            return EditResult::NothingToDo;
        }
        ++_revision;
        return _history.JumpTo(position, [this](IEditCommand& command, EditSide side) {
            const TilesCommand& tiles = static_cast<const TilesCommand&>(command);
            _map.tiles = side == EditSide::Before ? tiles.before : tiles.after;
            return true;
        });
    }

    StringView DemoMapDocument::GetBrushName() const {
        for (const DemoTile& tile : kTiles) {
            if (tile.tile == _brush) {
                return tile.name;
            }
        }
        return {};
    }

    AppDocumentResult DemoMapDocument::SetBrush(StringView name) {
        for (const DemoTile& tile : kTiles) {
            if (tile.name == name) {
                _brush = tile.tile;
                ++_revision;
                return {};
            }
        }
        return std::unexpected(Format("Which tile: empty, wall or water? '{}' is none", name));
    }

    AppDocumentResult DemoMapDocument::Fill(StringView label, char tile) {
        if (!TakesSteps()) {
            return std::unexpected(String("The map takes no edit now"));
        }
        String painted;
        painted.assign(_map.tiles.size(), tile);
        if (painted == _map.tiles) {
            return {};
        }
        EditStep step;
        step.label = String(label);
        step.commands.push_back(MakeUnique<TilesCommand>(_map.tiles, painted));
        _map.tiles = std::move(painted);
        _history.Push(std::move(step));
        ++_revision;
        return {};
    }

    void DemoMapDocument::Take(StringView name, DemoMap map) {
        _name = String(name);
        _path = name.empty() ? String() : DemoMapPath(name);
        _map = std::move(map);
        _history.Clear();
        ++_revision;
    }

}  // namespace BECore::Demo

#endif  // BE_WITH_EDITOR

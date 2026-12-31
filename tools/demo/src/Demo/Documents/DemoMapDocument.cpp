#include "DemoMapDocument.h"

#if BE_WITH_EDITOR

#include <BECore/Control/ControlJobs.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/RenderEvents.h>
#include <Generated/DemoMapDocument.gen.hpp>
#include <cmath>

namespace BECore::Demo {

    namespace {

        struct DemoTile {
            StringView name;
            char tile;
        };

        constexpr DemoTile kTiles[] = {{"empty", DemoMap::kEmpty}, {"wall", DemoMap::kWall}, {"water", DemoMap::kWater}};

        constexpr StringView kPanels[] = {"DemoMapPanel"};

        constexpr Color kEmptyColor{44, 48, 58, 235};
        constexpr Color kWallColor{172, 142, 104, 255};
        constexpr Color kWaterColor{64, 128, 208, 255};
        constexpr Color kHoverColor{255, 220, 90, 255};
        /// The gap between tiles, which draws the grid: a share of the tile, never thinner than a pixel
        constexpr float kGapShare = 0.06f;
        constexpr float kMinGap = 1.0f;
        constexpr float kHoverThickness = 2.0f;
        /// How finely the way between two pointer events is walked: often enough that a fast stroke leaves no hole
        constexpr float kSamplesPerTile = 2.0f;
        /// A scatter takes every such tile of a row, and each row starts that many tiles further, so that the picked ones do not line up
        constexpr size_t kScatterStep = 5;
        constexpr size_t kScatterRowShift = 2;

        Color TileColor(char tile) {
            if (tile == DemoMap::kWall) {
                return kWallColor;
            }
            return tile == DemoMap::kWater ? kWaterColor : kEmptyColor;
        }

        void DrawFrame(IRenderer& renderer, Vec2 corner, float side) {
            renderer.DrawFilledRect(corner.x, corner.y, side, kHoverThickness, kHoverColor);
            renderer.DrawFilledRect(corner.x, corner.y + side - kHoverThickness, side, kHoverThickness, kHoverColor);
            renderer.DrawFilledRect(corner.x, corner.y, kHoverThickness, side, kHoverColor);
            renderer.DrawFilledRect(corner.x + side - kHoverThickness, corner.y, kHoverThickness, side, kHoverColor);
        }

    }  // namespace

    class DemoMapDocument::TilesCommand : public IEditCommand {
    public:
        TilesCommand(String before, String after) : before(std::move(before)), after(std::move(after)) {}

        String before;
        String after;
    };

    /**
     * @brief The operation of `demomap.scatter`: picks tiles a row a frame and, after the last row, paints them with the brush it started with, as one step
     *
     * The map and its history are not touched before that, so a cancel has nothing to take back.
     */
    class DemoMapDocument::Scatter : public IControlJobKind, public SubscriptionHolder {
    public:
        explicit Scatter(DemoMapDocument& document) : _document(document) {
            Subscribe<RenderEvents::NewFrameEvent, &Scatter::OnNewFrame>(this);
        }

        AppDocumentResult Start() {
            if (!_document.TakesSteps()) {
                return std::unexpected(String("The map takes no edit now"));
            }
            if (IsRunning()) {
                return std::unexpected(String("A scatter is under way"));
            }
            ++_operation;
            _state = ControlJobState::Running;
            _tile = _document._brush;
            _row = 0;
            _rows = _document._map.GetHeight();
            _picked.clear();
            _frames = CoreManager::GetFrameDemand().Hold(AnimationFrameClass::FiniteEffect);
            return {};
        }

        [[nodiscard]] uint64_t GetOperation() const override {
            return _operation;
        }

        [[nodiscard]] bool IsRunning() const override {
            return _state == ControlJobState::Running;
        }

        void Read(ControlJobReading& reading) override {
            reading.state = _state;
            if (_rows > 0) {
                reading.fraction = static_cast<float>(_row) / static_cast<float>(_rows);
            }
            reading.text = "{} of {} row(s)"_format(_row, _rows);
            if (_state == ControlJobState::Failed) {
                reading.error = "the map took no edit at the end";
            }
        }

        ControlJobLineWindow ReadLines(uint64_t /*from*/, size_t /*max*/, Vector<ControlJobLine>& /*out*/) override {
            return {};
        }

        void Cancel() override {
            if (IsRunning()) {
                End(ControlJobState::Cancelled);
            }
        }

    private:
        void OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
            if (!IsRunning()) {
                return;
            }
            const size_t width = _document._map.width;
            for (size_t column = 0; column < width; ++column) {
                if ((column + _row * kScatterRowShift) % kScatterStep == 0) {
                    _picked.push_back(_row * width + column);
                }
            }
            if (++_row == _rows) {
                Apply();
            }
        }

        void Apply() {
            if (!_document.TakesSteps()) {
                End(ControlJobState::Failed);
                return;
            }
            _document.EndStroke();
            String before = _document._map.tiles;
            for (const size_t index : _picked) {
                _document._map.tiles[index] = _tile;
            }
            if (_document._map.tiles != before) {
                _document.PushStep("Scatter", std::move(before));
                ++_document._revision;
            }
            End(ControlJobState::Succeeded);
        }

        void End(ControlJobState state) {
            _state = state;
            _frames.Release();
        }

        DemoMapDocument& _document;
        FrameToken _frames;  // held while it runs, so an editor that sleeps between inputs goes on
        ControlJobState _state = ControlJobState::Succeeded;
        uint64_t _operation = 0;
        Vector<size_t> _picked;
        size_t _row = 0;
        size_t _rows = 0;
        char _tile = DemoMap::kEmpty;
    };

    DemoMapDocument::DemoMapDocument() : DemoMapDocument(CoreManager::GetFileSystem()) {}

    DemoMapDocument::DemoMapDocument(const FileSystem& files) : _files(files), _scatter(MakeUnique<Scatter>(*this)) {}

    DemoMapDocument::~DemoMapDocument() = default;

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

        AppDocumentCommand& scatter = commands.emplace_back();
        scatter.name = "scatter";
        scatter.title = "Scatter Brush";
        scatter.run = [this](StringView) { return _scatter->Start(); };
        scatter.job = _scatter.get();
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
        EndStroke();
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

    bool DemoMapDocument::IsDirty() const {
        return (_stroke && _stroke->changed) || IAppDocument::IsDirty();
    }

    EditResult DemoMapDocument::JumpTo(size_t position) {
        if (!TakesSteps()) {
            return EditResult::NothingToDo;
        }
        // The caller counted `position` on a history without the stroke: an undo of one step in the middle of a stroke means the stroke
        const size_t counted = _history.GetPosition();
        if (EndStroke() && position + 1 == counted) {
            position = _history.GetPosition() - 1;
        }
        ++_revision;
        return _history.JumpTo(position, [this](IEditCommand& command, EditSide side) {
            const TilesCommand& tiles = static_cast<const TilesCommand&>(command);
            _map.tiles = side == EditSide::Before ? tiles.before : tiles.after;
            return true;
        });
    }

    void DemoMapDocument::OnPointer(const AppDocumentPointerEvent& event) {
        const Vec2 point = FitDemoMap(_map, event.targetSize).ToTiles(event.target);
        const bool gone = event.phase == AppDocumentPointerPhase::Leave || event.phase == AppDocumentPointerPhase::Cancel;
        _hovered = gone ? Optional<size_t>() : FindDemoTile(_map, point);

        if (event.phase == AppDocumentPointerPhase::Press && TakesSteps()) {
            const char tile = event.button == AppDocumentPointerButton::Right ? DemoMap::kEmpty : _brush;
            _stroke = Stroke{_map.tiles, point, tile};
            PaintTo(point);
        } else if (event.phase == AppDocumentPointerPhase::Drag) {
            PaintTo(point);
        } else if (event.phase == AppDocumentPointerPhase::Release) {
            PaintTo(point);
            EndStroke();
        } else if (event.phase == AppDocumentPointerPhase::Cancel) {
            CancelStroke();
        }
    }

    void DemoMapDocument::Draw(IRenderer& renderer, const Scene* /*scene*/) {
        const DemoMapFit fit = FitDemoMap(_map, {renderer.GetOutputWidth(), renderer.GetOutputHeight()});
        if (fit.tileSize <= 0.0f) {
            return;
        }
        const float gap = std::max(kMinGap, fit.tileSize * kGapShare);
        const float side = fit.tileSize - gap;
        const auto cornerOf = [&](size_t index) {
            const Vec2 tile{static_cast<float>(index % _map.width), static_cast<float>(index / _map.width)};
            return fit.origin + tile * fit.tileSize + Vec2{gap, gap} * 0.5f;
        };
        for (size_t index = 0; index < _map.tiles.size(); ++index) {
            const Vec2 corner = cornerOf(index);
            renderer.DrawFilledRect(corner.x, corner.y, side, side, TileColor(_map.tiles[index]));
        }
        if (_hovered) {
            DrawFrame(renderer, cornerOf(*_hovered), side);
        }
    }

    void DemoMapDocument::PaintTo(Vec2 point) {
        if (!_stroke || !TakesSteps()) {
            return;
        }
        const Vec2 from = _stroke->last;
        const Vec2 way = point - from;
        const int samples = std::max(1, static_cast<int>(std::ceil(std::max(std::abs(way.x), std::abs(way.y)) * kSamplesPerTile)));
        for (int sample = 0; sample <= samples; ++sample) {
            const Optional<size_t> index = FindDemoTile(_map, from + way * (static_cast<float>(sample) / static_cast<float>(samples)));
            if (index && _map.tiles[*index] != _stroke->tile) {
                _map.tiles[*index] = _stroke->tile;
                _stroke->changed = true;
                ++_revision;
            }
        }
        _stroke->last = point;
    }

    bool DemoMapDocument::EndStroke() {
        if (!_stroke) {
            return false;
        }
        const bool changed = _stroke->changed;
        if (changed) {
            PushStep(_stroke->tile == DemoMap::kEmpty ? "Erase" : "Paint", std::move(_stroke->before));
        }
        _stroke.reset();
        return changed;
    }

    void DemoMapDocument::CancelStroke() {
        if (_stroke && _stroke->changed) {
            _map.tiles = std::move(_stroke->before);
            ++_revision;
        }
        _stroke.reset();
    }

    void DemoMapDocument::PushStep(StringView label, String before) {
        EditStep step;
        step.label = String(label);
        step.commands.push_back(MakeUnique<TilesCommand>(std::move(before), _map.tiles));
        _history.Push(std::move(step));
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
        EndStroke();
        String before = _map.tiles;
        _map.tiles.assign(before.size(), tile);
        if (_map.tiles == before) {
            return {};
        }
        PushStep(label, std::move(before));
        ++_revision;
        return {};
    }

    void DemoMapDocument::Take(StringView name, DemoMap map) {
        _scatter->Cancel();  // it picked tiles of the map that goes
        _name = String(name);
        _path = name.empty() ? String() : DemoMapPath(name);
        _map = std::move(map);
        _stroke.reset();
        _hovered.reset();
        _history.Clear();
        ++_revision;
    }

}  // namespace BECore::Demo

#endif  // BE_WITH_EDITOR

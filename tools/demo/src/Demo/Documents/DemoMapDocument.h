#pragma once

#if BE_WITH_EDITOR

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Demo/Documents/DemoMap.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <Widgets/AppDocuments/IAppDocumentTool.h>
#include <cstdint>

namespace BECore::Demo {

    /**
     * @brief The document of BagiDemo's editor, the example an app copies (`tools/demo/CLAUDE.md`): one map, its brush and the history of its edits
     *
     * `demomap.fill` and `demomap.clear` are steps of the history; `demomap.brush` picks what a fill or a stroke paints and is no edit. `demomap.scatter` paints
     * over several frames: the example of a command that is a job (`AppDocumentCommand::job`). The document is its own viewport tool: the left button paints the
     * map, the right one erases, and a press to its release is one step.
     */
    class DemoMapDocument : public IAppDocument, public IAppDocumentTool {
        BE_CLASS(DemoMapDocument)
    public:
        /// Reads and writes through the engine's file system
        DemoMapDocument();
        /// @p files outlives the document
        explicit DemoMapDocument(const FileSystem& files);
        ~DemoMapDocument() override;

        [[nodiscard]] PoolString GetKind() const override;
        [[nodiscard]] StringView GetTitle() const override;
        [[nodiscard]] Vector<String> ListNames() const override;
        void DeclareCommands(Vector<AppDocumentCommand>& commands) override;
        [[nodiscard]] Span<const StringView> GetPanelAssets() const override;

        [[nodiscard]] AppDocumentResult New(StringView name) override;
        [[nodiscard]] AppDocumentResult Open(StringView name) override;
        [[nodiscard]] AppDocumentResult Save() override;
        void Close() override;

        [[nodiscard]] StringView GetDocumentPath() const override {
            return _path;
        }
        [[nodiscard]] const CommandHistory& GetHistory() const override {
            return _history;
        }
        [[nodiscard]] StringView GetDocumentName() const override {
            return _name;
        }
        [[nodiscard]] bool IsDirty() const override;
        EditResult JumpTo(size_t position) override;

        [[nodiscard]] IAppDocumentTool* GetViewportTool() override {
            return this;
        }
        void OnPointer(const AppDocumentPointerEvent& event) override;
        void Draw(IRenderer& renderer, const Scene* scene) override;

        [[nodiscard]] const DemoMap& GetMap() const {
            return _map;
        }
        /// `empty`, `wall` or `water`
        [[nodiscard]] StringView GetBrushName() const;

        /// Moves on every change of what the panel shows
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

    private:
        class Scatter;
        class TilesCommand;

        /// A press that is still held: it paints the map at once and becomes a step when it ends
        struct Stroke {
            String before;  ///< the tiles as the press found them
            Vec2 last;      ///< where the pointer was, in tiles (`DemoMapFit::ToTiles`)
            char tile = DemoMap::kEmpty;
            bool changed = false;
        };

        AppDocumentResult SetBrush(StringView name);
        /// Paints every tile with @p tile as one step called @p label
        AppDocumentResult Fill(StringView label, char tile);
        void Take(StringView name, DemoMap map);
        /// Paints every tile the pointer crossed on its way from the stroke's last point to @p point
        void PaintTo(Vec2 point);
        /// Pushes the stroke as one step; false when there was none or it changed nothing
        bool EndStroke();
        void CancelStroke();
        /// One step from @p before to the tiles as they are now
        void PushStep(StringView label, String before);

        const FileSystem& _files;
        String _name;  // empty: nothing is open
        String _path;
        DemoMap _map;
        CommandHistory _history;
        char _brush = DemoMap::kWall;
        Optional<Stroke> _stroke;
        Optional<size_t> _hovered;  // the tile under the pointer
        uint64_t _revision = 0;
        UniquePtr<Scatter> _scatter;
    };

}  // namespace BECore::Demo

#endif  // BE_WITH_EDITOR

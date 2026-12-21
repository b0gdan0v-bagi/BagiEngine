#pragma once

#if BE_WITH_EDITOR

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Demo/Documents/DemoMap.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <cstdint>

namespace BECore::Demo {

    /**
     * @brief The document of BagiDemo's editor, the example an app copies (`tools/demo/CLAUDE.md`): one map, its brush and the history of its edits
     *
     * `demomap.fill` and `demomap.clear` are steps of the history; `demomap.brush` picks what a fill paints and is no edit.
     */
    class DemoMapDocument : public IAppDocument {
        BE_CLASS(DemoMapDocument)
    public:
        /// Reads and writes through the engine's file system
        DemoMapDocument();
        /// @p files outlives the document
        explicit DemoMapDocument(const FileSystem& files);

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
        EditResult JumpTo(size_t position) override;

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
        class TilesCommand;

        AppDocumentResult SetBrush(StringView name);
        /// Paints every tile with @p tile as one step called @p label
        AppDocumentResult Fill(StringView label, char tile);
        void Take(StringView name, DemoMap map);

        const FileSystem& _files;
        String _name;  // empty: nothing is open
        String _path;
        DemoMap _map;
        CommandHistory _history;
        char _brush = DemoMap::kWall;
        uint64_t _revision = 0;
    };

}  // namespace BECore::Demo

#endif  // BE_WITH_EDITOR

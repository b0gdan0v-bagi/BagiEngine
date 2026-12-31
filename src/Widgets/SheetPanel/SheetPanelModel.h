#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/SheetPanel/SheetPanelSlots.h>
#include <cstdint>

namespace BECore {

    class FileSystem;
    class SheetLibrary;
    struct LoadedSheet;

    /// A sheet of the list
    struct SheetPanelSheetRow {
        BE_CLASS(SheetPanelSheetRow)

        BE_REFLECT_FIELD String name;  ///< the argument of `sheet.select`
        /// `ok`, how many limits are broken, or `errors`
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD PanelTextStyle stateStyle = PanelTextStyle::Success;
        BE_REFLECT_FIELD bool selected = false;
    };

    /// A row of the chosen sheet as text
    struct SheetPanelValueRow {
        BE_CLASS(SheetPanelValueRow)

        BE_REFLECT_FIELD String title;  ///< the row's title, its name when it has none
        /// With its unit; empty for a sheet with errors
        BE_REFLECT_FIELD String value;
        BE_REFLECT_FIELD String limit;
        BE_REFLECT_FIELD PanelTextStyle limitStyle = PanelTextStyle::Normal;
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD PanelTextStyle errorStyle = PanelTextStyle::Error;
    };

    /// A report template of the project
    struct SheetPanelTemplateRow {
        BE_CLASS(SheetPanelTemplateRow)

        BE_REFLECT_FIELD String name;    ///< the path under the reports folder
        BE_REFLECT_FIELD String path;    ///< the argument of `sheet.fill`
        BE_REFLECT_FIELD String action;  ///< the label of the button
    };

    /// What `SheetPanel.xml` binds to
    struct SheetPanelView {
        BE_CLASS(SheetPanelView)

        BE_REFLECT_FIELD Vector<SheetPanelSheetRow> sheets;
        BE_REFLECT_FIELD Vector<SheetPanelValueRow> rows;
        BE_REFLECT_FIELD Vector<SheetPanelTemplateRow> templates;
        /// What is wrong with the chosen sheet as a whole
        BE_REFLECT_FIELD String sheetError;
        /// What the last action did, or why it did nothing
        BE_REFLECT_FIELD String answer;
        BE_REFLECT_FIELD String refusal;
        BE_REFLECT_FIELD bool hasSheet = false;
        /// The chosen sheet has values
        BE_REFLECT_FIELD bool canExport = false;
    };

    /**
     * @brief The model of the Sheet panel asset: the calculation sheets of the project, the rows of the chosen one, its LaTeX and the report templates
     *
     * Commands, run while the panel is open: `sheet.select` (the argument is a sheet's name), `sheet.edit`, `sheet.copyLatex`, `sheet.exportLatex` and
     * `sheet.fill` (the argument is a listed template's path). The view is made again only when `SheetLibrary::GetVersion()` or the choice moved, so a
     * steady frame allocates nothing; the reports folder is listed when the panel opens or gets the focus.
     */
    class SheetPanelModel : public IPanelModel {
        BE_CLASS(SheetPanelModel)
    public:
        /// The signature of `Clipboard::SetText`
        using Copier = MoveOnlyFunction<bool(StringView)>;

        SheetPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Initialize() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        void OnFocusGained() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The library whose sheets are shown and the files the reports are in; those of `CoreManager` unless a test sets others. Both must outlive the model
        void SetSources(const SheetLibrary& sheets, const FileSystem& files);

        /// Replaces the clipboard of `CoreManager`
        void SetCopier(Copier copier);

        [[nodiscard]] const SheetPanelView& GetView() const {
            return _view;
        }

        /// The chosen sheet, or null. Valid until the next change of a sheet
        [[nodiscard]] const LoadedSheet* GetChosenSheet() const;

        /// Grows each time the view is made again: what the drawer of the equations compares to know that its copy is old
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

    private:
        [[nodiscard]] const SheetLibrary& Sheets() const;
        [[nodiscard]] const FileSystem& Files() const;
        void Rebuild();
        void RebuildRows(const LoadedSheet& sheet);
        void ListTemplates();
        void RebuildTemplateRows();

        void Select(StringView name);
        void CopyLatex();
        void ExportLatex();
        void Fill(StringView templatePath);
        void Answer(String text);
        void Refuse(String text);

        SheetPanelView _view;
        const SheetLibrary* _sheets = nullptr;
        const FileSystem* _files = nullptr;
        Copier _copier;
        /// Every report file outside the output folder, as listed last
        Vector<String> _templatePaths;
        String _chosen;
        Optional<uint64_t> _builtVersion;
        uint64_t _revision = 0;
        SheetPanelSlots _slots{*this};
    };

}  // namespace BECore

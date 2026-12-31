#include "SheetPanelModel.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Values/Sheet/SheetExport.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <EASTL/algorithm.h>
#include <Generated/SheetPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        constexpr StringView kOutputFolder = "out/";
        constexpr StringView kFillLabel = "Fill";
        constexpr StringView kLatexExtension = ".tex";
        constexpr StringView kMarkdownExtension = ".md";

        /// The file `sheet.exportLatex` writes
        String ExportPath(PoolString sheet) {
            return Format("{}{}{}", SheetExportLimits::kFolder, sheet.ToStringView(), kLatexExtension);
        }

        void AppendErrors(String& out, const Vector<SheetError>& errors, int32_t row) {
            for (const SheetError& error : errors) {
                if (error.row == row) {
                    if (!out.empty()) {
                        out += '\n';
                    }
                    out += error.text;
                }
            }
        }

        void AppendLimit(SheetPanelValueRow& out, StringView label, const SheetLimit& limit, const SheetRow& row) {
            if (!out.limit.empty()) {
                out.limit += "; ";
            }
            AppendFormat(out.limit, "{} {}", label, FormatSheetNumber(limit.bound, row.digits));
            if (!row.unit.empty()) {
                AppendFormat(out.limit, " {}", row.unit);
            }
            if (!limit.ok) {
                out.limit += " broken";
                out.limitStyle = PanelTextStyle::Error;
            }
            AppendFormat(out.limit, ", margin {}", FormatSheetNumber(limit.margin, row.digits));
        }

        int32_t CountBrokenLimits(const LoadedSheet& sheet) {
            int32_t broken = 0;
            for (const SheetRow& row : sheet.rows) {
                broken += (row.min && !row.min->ok) ? 1 : 0;
                broken += (row.max && !row.max->ok) ? 1 : 0;
            }
            return broken;
        }

    }  // namespace

    TypedRef SheetPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void SheetPanelModel::SetSources(const SheetLibrary& sheets, const FileSystem& files) {
        _sheets = &sheets;
        _files = &files;
        _builtVersion.reset();
    }

    void SheetPanelModel::SetCopier(Copier copier) {
        _copier = std::move(copier);
    }

    const SheetLibrary& SheetPanelModel::Sheets() const {
        return _sheets != nullptr ? *_sheets : CoreManager::GetSheets();
    }

    const FileSystem& SheetPanelModel::Files() const {
        return _files != nullptr ? *_files : CoreManager::GetFileSystem();
    }

    const LoadedSheet* SheetPanelModel::GetChosenSheet() const {
        return Sheets().Find(_chosen);
    }

    void SheetPanelModel::Initialize() {
        _slots.Register();
    }

    void SheetPanelModel::Update() {
        if (_builtVersion != Sheets().GetVersion()) {
            Rebuild();
        }
    }

    void SheetPanelModel::OnOpenChanged(bool open) {
        if (open) {
            ListTemplates();
        }
    }

    void SheetPanelModel::OnFocusGained() {
        ListTemplates();
    }

    void SheetPanelModel::Rebuild() {
        const SheetLibrary& sheets = Sheets();
        _builtVersion = sheets.GetVersion();
        ++_revision;
        const Span<const LoadedSheet> all = sheets.All();
        if (GetChosenSheet() == nullptr) {
            _chosen = all.empty() ? String{} : String(all.front().name.ToStringView());
        }

        _view.sheets.clear();
        for (const LoadedSheet& sheet : all) {
            SheetPanelSheetRow& row = _view.sheets.emplace_back();
            row.name = String(sheet.name.ToStringView());
            row.selected = row.name == _chosen;
            const int32_t broken = CountBrokenLimits(sheet);
            if (!sheet.errors.empty()) {
                row.state = "errors";
                row.stateStyle = PanelTextStyle::Error;
            } else if (broken > 0) {
                row.state = Format("{} {} broken", broken, broken == 1 ? "limit" : "limits");
                row.stateStyle = PanelTextStyle::Warning;
            } else {
                row.state = "ok";
            }
        }

        const LoadedSheet* chosen = GetChosenSheet();
        _view.hasSheet = chosen != nullptr;
        _view.canExport = chosen != nullptr && chosen->errors.empty();
        _view.rows.clear();
        _view.sheetError.clear();
        if (chosen != nullptr) {
            RebuildRows(*chosen);
        }
        RebuildTemplateRows();
    }

    void SheetPanelModel::RebuildRows(const LoadedSheet& sheet) {
        AppendErrors(_view.sheetError, sheet.errors, -1);

        const auto add = [&](StringView name, StringView title) {
            const int32_t index = static_cast<int32_t>(_view.rows.size());
            SheetPanelValueRow& row = _view.rows.emplace_back();
            row.title = String(title.empty() ? name : title);
            AppendErrors(row.error, sheet.errors, index);
        };
        for (const SheetInput& input : sheet.document.inputs) {
            add(input.name, input.title);
        }
        for (const SheetFormula& formula : sheet.document.formulas) {
            add(formula.name, formula.title);
        }

        // A sheet with errors has no computed rows
        for (size_t i = 0; i < sheet.rows.size() && i < _view.rows.size(); ++i) {
            const SheetRow& computed = sheet.rows[i];
            SheetPanelValueRow& row = _view.rows[i];
            row.value = FormatSheetValue(computed);
            if (!computed.unit.empty()) {
                AppendFormat(row.value, " {}", computed.unit);
            }
            if (computed.min) {
                AppendLimit(row, "min", *computed.min, computed);
            }
            if (computed.max) {
                AppendLimit(row, "max", *computed.max, computed);
            }
        }
    }

    void SheetPanelModel::ListTemplates() {
        _templatePaths.clear();
        const Array<StringView, 2> extensions = {kLatexExtension, kMarkdownExtension};
        const String outputs = Format("{}{}", SheetExportLimits::kFolder, kOutputFolder);
        for (const PoolString file : Files().EnumerateFiles(MountPoints::assets, Span<const StringView>(extensions.data(), extensions.size()))) {
            const StringView path = file.ToStringView();
            if (!path.starts_with(outputs) && CheckSheetExportPath(path)) {
                _templatePaths.emplace_back(path);
            }
        }
        RebuildTemplateRows();
    }

    void SheetPanelModel::RebuildTemplateRows() {
        const Span<const LoadedSheet> all = Sheets().All();
        _view.templates.clear();
        for (const String& path : _templatePaths) {
            // The export of a sheet is written over by the next one: it is no template
            const bool isExport = eastl::any_of(all.begin(), all.end(), [&path](const LoadedSheet& sheet) { return ExportPath(sheet.name) == path; });
            if (!isExport) {
                SheetPanelTemplateRow& row = _view.templates.emplace_back();
                row.name = String(StringView(path).substr(SheetExportLimits::kFolder.size()));
                row.path = path;
                row.action = String(kFillLabel);
            }
        }
    }

    bool SheetPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kSheetSelect)) {
            Select(argument);
        } else if (is(EditorCommandIds::kSheetEdit)) {
            if (const LoadedSheet* chosen = GetChosenSheet()) {
                EditorCommandEvent::Emit(EditorCommandIds::kConfigEditorSelect, String(chosen->name.ToStringView()));
            }
        } else if (is(EditorCommandIds::kSheetCopyLatex)) {
            CopyLatex();
        } else if (is(EditorCommandIds::kSheetExportLatex)) {
            ExportLatex();
        } else if (is(EditorCommandIds::kSheetFill)) {
            Fill(argument);
        } else {
            return false;
        }
        return true;
    }

    void SheetPanelModel::Select(StringView name) {
        if (Sheets().Find(name) == nullptr) {
            Refuse("There is no such sheet");
            return;
        }
        _chosen = String(name);
        _view.answer.clear();
        _view.refusal.clear();
        Rebuild();
    }

    void SheetPanelModel::CopyLatex() {
        Vector<String> written;
        const auto text = ExportSheetLatex(Files(), Sheets(), _chosen, std::nullopt, written);
        if (!text) {
            Refuse(text.error().message);
            return;
        }
        const bool copied = _copier ? _copier(*text) : CoreManager::GetClipboard().SetText(*text);
        if (copied) {
            Answer("The LaTeX is on the clipboard");
        } else {
            Refuse("The clipboard did not take the text");
        }
    }

    void SheetPanelModel::ExportLatex() {
        const LoadedSheet* chosen = GetChosenSheet();
        const String out = chosen != nullptr ? ExportPath(chosen->name) : String{};
        Vector<String> written;
        const auto text = ExportSheetLatex(Files(), Sheets(), _chosen, chosen != nullptr ? Optional<StringView>(out) : std::nullopt, written);
        if (!text) {
            Refuse(text.error().message);
            return;
        }
        Answer(Format("Written {}", out));
        ListTemplates();
    }

    void SheetPanelModel::Fill(StringView templatePath) {
        const bool listed = eastl::any_of(_view.templates.begin(), _view.templates.end(), [templatePath](const SheetPanelTemplateRow& row) { return templatePath == StringView(row.path); });
        if (!listed) {
            Refuse("There is no such template under assets/reports/");
            return;
        }
        // The row may be gone after the listing below
        const String path(templatePath);
        const String out = Format("{}{}{}", SheetExportLimits::kFolder, kOutputFolder, StringView(path).substr(SheetExportLimits::kFolder.size()));
        Vector<String> written;
        const auto text = FillSheetReportFile(Files(), Sheets(), path, std::nullopt, Optional<StringView>(out), written);
        if (!text) {
            Refuse(text.error().message);
            return;
        }
        Answer(Format("Written {}", out));
    }

    void SheetPanelModel::Answer(String text) {
        _view.answer = std::move(text);
        _view.refusal.clear();
    }

    void SheetPanelModel::Refuse(String text) {
        _view.refusal = std::move(text);
        _view.answer.clear();
    }

}  // namespace BECore

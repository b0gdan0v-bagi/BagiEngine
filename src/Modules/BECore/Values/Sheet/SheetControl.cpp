#include "SheetControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Values/Sheet/SheetExport.h>
#include <BECore/Values/Sheet/SheetLibrary.h>

namespace BECore {

    namespace {

        int64_t BrokenLimits(const LoadedSheet& sheet) {
            const auto broken = [](const Optional<SheetLimit>& limit) { return limit.has_value() && !limit->ok ? 1 : 0; };
            int64_t count = 0;
            for (const SheetRow& row : sheet.rows) {
                count += broken(row.min) + broken(row.max);
            }
            return count;
        }

        void WriteTextUnlessEmpty(JsonWriter& writer, StringView key, const String& text) {
            if (!text.empty()) {
                writer.Member(key, StringView(text));
            }
        }

        void WriteLimit(JsonWriter& writer, StringView key, const Optional<SheetLimit>& limit) {
            if (!limit.has_value()) {
                return;
            }
            writer.Key(key);
            writer.BeginObject();
            writer.Member("bound", limit->bound);
            if (limit->factor.has_value()) {
                writer.Member("factor", *limit->factor);
            }
            writer.Member("margin", limit->margin);
            writer.Member("ok", limit->ok);
            writer.EndObject();
        }

        // Every writer below keeps its keys in byte order, as a hand-written answer does (`Control/CLAUDE.md`, "JSON rules")

        void WriteList(JsonWriter& writer, Span<const LoadedSheet> sheets) {
            writer.BeginObject();
            writer.Key("sheets");
            writer.BeginArray();
            for (const LoadedSheet& sheet : sheets) {
                writer.BeginObject();
                writer.Member("brokenLimits", BrokenLimits(sheet));
                writer.Member("errors", static_cast<int64_t>(sheet.errors.size()));
                writer.Member("name", sheet.name.ToStringView());
                writer.Member("ok", sheet.errors.empty());
                writer.Member("rows", static_cast<int64_t>(sheet.rows.size()));
                writer.EndObject();
            }
            writer.EndArray();
            writer.EndObject();
        }

        void WriteSheet(JsonWriter& writer, const LoadedSheet& sheet) {
            writer.BeginObject();
            if (!sheet.errors.empty()) {
                writer.Key("errors");
                writer.BeginArray();
                for (const SheetError& error : sheet.errors) {
                    writer.Value(StringView(error.text));
                }
                writer.EndArray();
            }
            writer.Member("name", sheet.name.ToStringView());
            writer.Member("ok", sheet.errors.empty());
            if (sheet.errors.empty()) {
                writer.Key("rows");
                writer.BeginArray();
                for (const SheetRow& row : sheet.rows) {
                    writer.BeginObject();
                    WriteTextUnlessEmpty(writer, "expr", row.expr);
                    WriteLimit(writer, "max", row.max);
                    WriteLimit(writer, "min", row.min);
                    writer.Member("name", StringView(row.name));
                    WriteTextUnlessEmpty(writer, "symbol", row.symbol);
                    WriteTextUnlessEmpty(writer, "title", row.title);
                    WriteTextUnlessEmpty(writer, "unit", row.unit);
                    writer.Member("value", row.value);
                    writer.EndObject();
                }
                writer.EndArray();
            }
            writer.EndObject();
        }

        void HandleSheetRead(ControlCall& call, const SheetLibrary& sheets) {
            const auto named = ReadOptionalParam<String>(call.Params(), "sheet");
            if (!named) {
                call.Fail(named.error());
                return;
            }
            if (!named->has_value()) {
                call.Reply([&](JsonWriter& writer) { WriteList(writer, sheets.All()); });
                return;
            }
            const LoadedSheet* sheet = sheets.Find(**named);
            if (sheet == nullptr) {
                call.Fail(MakeControlError(SheetControlErrors::kUnknownSheet, Format("There is no sheet '{}'; sheet_read {{}} lists the sheets", ShownClientText(**named))));
                return;
            }
            call.Reply([&](JsonWriter& writer) { WriteSheet(writer, *sheet); });
        }

        StringView CodeOf(SheetExportFailure failure) {
            switch (failure) {
                case SheetExportFailure::InvalidParams:
                    return ControlErrors::kInvalidParams;
                case SheetExportFailure::UnknownSheet:
                    return SheetControlErrors::kUnknownSheet;
                case SheetExportFailure::Report:
                    return SheetControlErrors::kReportFailed;
                case SheetExportFailure::Write:
                    return SheetControlErrors::kWriteFailed;
            }
            return ControlErrors::kInvalidParams;
        }

        void HandleSheetExport(ControlCall& call, ControlService& service, const SheetLibrary& sheets, const FileSystem& files) {
            const auto sheet = ReadOptionalParam<String>(call.Params(), "sheet");
            const auto templatePath = ReadOptionalParam<String>(call.Params(), "template");
            const auto text = ReadOptionalParam<String>(call.Params(), "text");
            const auto out = ReadOptionalParam<String>(call.Params(), "out");
            for (const auto* param : {&sheet, &templatePath, &text, &out}) {
                if (!*param) {
                    call.Fail(param->error());
                    return;
                }
            }
            if (sheet->has_value() == templatePath->has_value()) {
                call.Fail(ControlErrors::kInvalidParams, "pass exactly one of 'sheet' and 'template'");
                return;
            }
            if (sheet->has_value() && text->has_value()) {
                call.Fail(ControlErrors::kInvalidParams, "'text' is the text of a template: pass it with 'template'");
                return;
            }
            const auto view = [](const Optional<String>& value) { return value ? Optional<StringView>(StringView(*value)) : std::nullopt; };
            Vector<String> written;
            const auto result = sheet->has_value() ? ExportSheetLatex(files, sheets, StringView(**sheet), view(*out), written)
                                                   : FillSheetReportFile(files, sheets, StringView(**templatePath), view(*text), view(*out), written);
            // A template is saved before the fill, so a failed call may have written
            for (const String& path : written) {
                service.ReportFileTouch(path, ControlFileChange::PastUndo);
            }
            if (!result) {
                call.Fail(CodeOf(result.error().failure), result.error().message);
                return;
            }
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                if (out->has_value()) {
                    writer.Member("path", StringView(**out));
                }
                writer.Member("text", StringView(*result));
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterSheetControl(ControlService& service, const SheetLibrary* sheets, const FileSystem* files) {
        service.RegisterHandler("sheet_read", [sheets](ControlCall& call) { HandleSheetRead(call, sheets != nullptr ? *sheets : CoreManager::GetSheets()); });
        service.DescribeMethod("sheet_read", {"The calculation sheets of the project: without `sheet` each with its state, with it every row (value, unit, formula, limits) or the errors",
                                              {{"sheet", "string", false, "A sheet's name, its config's file stem; default lists the sheets"}},
                                              /*quiet=*/true});
        service.RegisterHandler("sheet_export", [&service, sheets, files](ControlCall& call) {
            HandleSheetExport(call, service, sheets != nullptr ? *sheets : CoreManager::GetSheets(), files != nullptr ? *files : CoreManager::GetFileSystem());
        });
        service.DescribeMethod("sheet_export", {"A sheet as a LaTeX document, or a report template filled with the values of the sheets, answered as `text` and written to `out`",
                                                {{"sheet", "string", false, "A sheet to write as LaTeX; exactly one of `sheet` and `template`"},
                                                 {"template", "string", false, "A .md or .tex template under assets/reports/"},
                                                 {"text", "string", false, "Saved as the template before it is filled"},
                                                 {"out", "string", false, "A file under assets/reports/ that takes the result"}}});
    }

}  // namespace BECore

#include "SheetControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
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

    }  // namespace

    void RegisterSheetControl(ControlService& service, const SheetLibrary* sheets) {
        service.RegisterHandler("sheet_read", [sheets](ControlCall& call) { HandleSheetRead(call, sheets != nullptr ? *sheets : CoreManager::GetSheets()); });
        service.DescribeMethod("sheet_read", {"The calculation sheets of the project: without `sheet` each with its state, with it every row (value, unit, formula, limits) or the errors",
                                              {{"sheet", "string", false, "A sheet's name, its config's file stem; default lists the sheets"}},
                                              /*quiet=*/true});
    }

}  // namespace BECore

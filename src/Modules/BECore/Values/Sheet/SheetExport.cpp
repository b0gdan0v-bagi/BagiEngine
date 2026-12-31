#include "SheetExport.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Values/Sheet/SheetLatex.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        using SheetExportLimits::kLatexExtension;
        using SheetExportLimits::kMarkdownExtension;

        /// The last line of every file an export writes: what tells it from a file of a person
        constexpr StringView kLatexMark = "% Written by sheet_export: the next export replaces this file";
        constexpr StringView kMarkdownMark = "<!-- Written by sheet_export: the next export replaces this file -->";

        StringView ExportMark(SheetReportFormat format) {
            return format == SheetReportFormat::Latex ? kLatexMark : kMarkdownMark;
        }

        std::unexpected<SheetExportError> Fail(SheetExportFailure failure, String message) {
            return std::unexpected(SheetExportError{failure, std::move(message)});
        }

        /// The file @p path names when a content layer holds it, else empty: a lookup also finds files beside the content
        Path FindContentFile(const FileSystem& files, StringView path) {
            const Path found = files.ResolvePath(path);
            const Vector<Path>& layers = files.GetMountLayers(MountPoints::assets);
            const bool inLayer = eastl::any_of(layers.begin(), layers.end(), [&found](const Path& layer) { return found.IsUnder(layer); });
            return inLayer ? found : Path{};
        }

        std::expected<void, SheetExportError> Write(const FileSystem& files, StringView path, StringView text, Vector<String>& written) {
            const Path existing = FindContentFile(files, path);
            const Path target = existing.Empty() ? files.PathInTopLayer(path) : files.WriteTarget(existing);
            if (target.Empty()) {
                return Fail(SheetExportFailure::Write, Format("{}: no content folder takes a new file", path));
            }
            if (const auto result = WriteFileAtomically(target.View(), text); !result) {
                return Fail(SheetExportFailure::Write, result.error());
            }
            NoteProjectFileWritten(files, target);
            written.emplace_back(path);
            return {};
        }

        std::expected<void, SheetExportError> CheckReplaceable(const FileSystem& files, StringView out) {
            if (!FindContentFile(files, out).Empty() && !IsSheetExport(files, out)) {
                return Fail(SheetExportFailure::InvalidParams, Format("'{}' is no earlier export, so it stays as it is: name another file, or rename that one", ShownClientText(out)));
            }
            return {};
        }

        /// Writes @p text as an export into @p out
        std::expected<void, SheetExportError> WriteExport(const FileSystem& files, StringView out, StringView text, SheetReportFormat format, Vector<String>& written) {
            if (const auto checked = CheckReplaceable(files, out); !checked) {
                return checked;
            }
            const String marked = Format("{}{}{}\n", text, text.ends_with('\n') ? "" : "\n", ExportMark(format));
            return Write(files, out, marked, written);
        }

        /// A `.` part spells one file in two ways, and Windows drops the dots and blanks a part ends in
        bool HasAliasedPart(StringView path) {
            return path.find("./") != StringView::npos || path.find(" /") != StringView::npos;
        }

        /// @p out, which has to be a report file of @p format
        std::expected<void, SheetExportError> CheckOutput(StringView out, SheetReportFormat format) {
            const auto found = CheckSheetExportPath(out);
            if (!found) {
                return Fail(SheetExportFailure::InvalidParams, found.error());
            }
            if (*found != format) {
                return Fail(SheetExportFailure::InvalidParams, Format("'{}' has to end in {}", ShownClientText(out), format == SheetReportFormat::Latex ? kLatexExtension : kMarkdownExtension));
            }
            return {};
        }

    }  // namespace

    std::expected<SheetReportFormat, String> CheckSheetExportPath(StringView path) {
        const bool confined = path.size() <= SheetExportLimits::kMaxPathBytes && path.starts_with(SheetExportLimits::kFolder) && path.find('\\') == StringView::npos && !HasAliasedPart(path) &&
                              IsConfinedVirtualPath(path);
        if (confined) {
            if (path.ends_with(kLatexExtension)) {
                return SheetReportFormat::Latex;
            }
            if (path.ends_with(kMarkdownExtension)) {
                return SheetReportFormat::Markdown;
            }
        }
        return std::unexpected(Format("'{}' is no report file: it has to lie under {} and end in {} or {}", ShownClientText(path), SheetExportLimits::kFolder, kLatexExtension, kMarkdownExtension));
    }

    bool IsSheetExport(const FileSystem& files, StringView path) {
        const auto format = CheckSheetExportPath(path);
        if (!format) {
            return false;
        }
        const Path found = FindContentFile(files, path);
        if (found.Empty()) {
            return false;
        }
        const auto text = ReadTextFile(found.View(), SheetExportLimits::kMaxExportBytes);
        // A copy of an export that a person made a template keeps the mark
        return text && AsciiText::TrimWhitespace(*text).ends_with(ExportMark(*format)) && !HasSheetPlaceholder(*text);
    }

    std::expected<String, SheetExportError> ExportSheetLatex(const FileSystem& files, const SheetLibrary& sheets, StringView sheet, Optional<StringView> out, Vector<String>& written) {
        if (out) {
            if (const auto checked = CheckOutput(*out, SheetReportFormat::Latex); !checked) {
                return std::unexpected(checked.error());
            }
        }
        const LoadedSheet* loaded = sheets.Find(sheet);
        if (loaded == nullptr) {
            return Fail(SheetExportFailure::UnknownSheet, Format("There is no sheet '{}'; sheet_read {{}} lists the sheets", ShownClientText(sheet)));
        }
        if (!loaded->errors.empty()) {
            String message = Format("sheet '{}' has no values:", sheet);
            for (size_t i = 0; i < loaded->errors.size() && i < SheetReportLimits::kMaxProblems; ++i) {
                message += Format("\n{}", loaded->errors[i].text);
            }
            return Fail(SheetExportFailure::Report, std::move(message));
        }
        String text = SheetToLatex(*loaded);
        if (out) {
            if (const auto result = WriteExport(files, *out, text, SheetReportFormat::Latex, written); !result) {
                return std::unexpected(result.error());
            }
        }
        return text;
    }

    std::expected<String, SheetExportError> FillSheetReportFile(const FileSystem& files, const SheetLibrary& sheets, StringView templatePath, Optional<StringView> text, Optional<StringView> out,
                                                                Vector<String>& written) {
        const auto format = CheckSheetExportPath(templatePath);
        if (!format) {
            return Fail(SheetExportFailure::InvalidParams, format.error());
        }
        if (out) {
            if (const auto checked = CheckOutput(*out, *format); !checked) {
                return std::unexpected(checked.error());
            }
            // Some file systems fold the case
            if (AsciiText::EqualsIgnoreCase(*out, templatePath)) {
                return Fail(SheetExportFailure::InvalidParams, "the output cannot be the template");
            }
            // Before the template is saved, so that a refused call writes nothing
            if (const auto checked = CheckReplaceable(files, *out); !checked) {
                return std::unexpected(checked.error());
            }
        }
        if (text && text->size() > SheetExportLimits::kMaxTemplateBytes) {
            return Fail(SheetExportFailure::InvalidParams, Format("a template is at most {} bytes", SheetExportLimits::kMaxTemplateBytes));
        }

        String source;
        if (text) {
            if (const auto result = Write(files, templatePath, *text, written); !result) {
                return std::unexpected(result.error());
            }
            source = String(*text);
        } else {
            const Path found = FindContentFile(files, templatePath);
            if (found.Empty()) {
                return Fail(SheetExportFailure::InvalidParams, Format("there is no template '{}': pass its `text` to save it", templatePath));
            }
            auto read = ReadTextFile(found.View(), SheetExportLimits::kMaxTemplateBytes);
            if (!read) {
                return Fail(SheetExportFailure::InvalidParams, read.error());
            }
            source = std::move(*read);
        }

        auto filled = FillSheetReport(source, *format, sheets.All());
        if (!filled) {
            String message = Format("'{}' is not filled:", templatePath);
            for (const String& problem : filled.error()) {
                message += Format("\n{}", problem);
            }
            return Fail(SheetExportFailure::Report, std::move(message));
        }
        if (out) {
            if (const auto result = WriteExport(files, *out, *filled, *format, written); !result) {
                return std::unexpected(result.error());
            }
        }
        return std::move(*filled);
    }

}  // namespace BECore

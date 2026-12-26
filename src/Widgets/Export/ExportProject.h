#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    // What makes a project folder of data into an app or a web page. `tools/export/data_project.py` follows the same rules for the script, so the two change
    // together; `tools/export/tests/name_cases.json` holds both to the same names

    /// One entry of `apple.usage` of the project's `permissions.json`: a key of Info.plist and its text
    struct ExportUsageText {
        String key;
        String text;
    };

    /// What a project folder is made into
    struct ExportProject {
        /// Canonical: every link resolved
        Path folder;
        /// The program name: the file name of the bundle, the executable, the zip and the per-user folder
        String name;
        /// The manifest's `name` as written: what a page of the project is called
        String title;
        String startScene;
        /// In the file's order
        Vector<ExportUsageText> usage;
    };

    /// Whether the script's `str.strip` takes @p code away: a text of nothing else is blank
    [[nodiscard]] bool IsExportBlank(char32_t code);

    /// The manifest's `name` as a file name; an error sentence when nothing usable is left or the name is taken by one of the engine's programs
    [[nodiscard]] std::expected<String, String> ExportProgramName(StringView manifestName);

    /// The bundle id of the app of the program name @p programName
    [[nodiscard]] String ExportBundleId(StringView programName);

    /// What the project at @p folder is made into; reads only. An error sentence when a package of the editor cannot export it
    [[nodiscard]] std::expected<ExportProject, String> ReadExportProject(const Path& folder);

    using ExportContentVisitor = FunctionRef<std::expected<void, String>(const Path& relative, FileKind kind)>;

    /// Calls @p visit for every entry below @p folder that a package takes (no dot names and none of the editor's and the art pipeline's records),
    /// a folder before what is in it. A link to a folder is entered, so the depth is bound and a deeper tree is an error. The first error of
    /// @p visit or of the listing ends the walk
    [[nodiscard]] std::expected<void, String> WalkExportContent(const Path& folder, ExportContentVisitor visit);

}  // namespace BECore

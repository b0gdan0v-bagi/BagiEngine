#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/ToolProcess.h>
#include <atomic>
#include <expected>

namespace BECore {

    // What every export a package of the editor makes by itself shares: the rules of the output folder and its `.partial` / `.previous`
    // siblings, which are those of `tools/export/package_desktop.py`, and the lines and exit codes of a run (`tools/export/CLAUDE.md`, "Output")

    /// Runs one tool of the system: `RunTool`, or a test's stand-in
    using ExportToolRunner = FunctionRef<std::expected<ToolResult, String>(Span<const StringView> argv, const ToolRunLimits& limits)>;

    using ExportOutcome = std::expected<void, String>;

    /// The folders of a project, and of a content root, that hold its content
    inline constexpr StringView kExportContentMounts[] = {"config", "assets"};

    /// The shader sources an export leaves out, since neither a page nor a phone compiles one: a page everywhere, the APK only below `config/shaders/`
    inline constexpr StringView kExportShaderSources[] = {".slang", ".slangh"};

    inline constexpr StringView kExportChmod = "/bin/chmod";
    inline constexpr StringView kExportDitto = "/usr/bin/ditto";

    /// Whether the extension of @p path is one of `kExportShaderSources`, letter case included
    [[nodiscard]] bool IsExportShaderSource(StringView path);

    /// What an export answers for an entry of a content folder that is neither a file nor a folder
    [[nodiscard]] std::unexpected<String> UnreadableExportContent(const Path& file);

    [[nodiscard]] Path WithoutTrailingSeparator(const Path& path);

    /// @p path with its links resolved, as it is when that cannot be done
    [[nodiscard]] Path CanonicalOr(const Path& path);

    /// Whether @p path is @p folder or lies below it, also under another spelling of it (a link, another letter case)
    [[nodiscard]] bool IsExportWithin(const Path& path, const Path& folder);

    /**
     * @brief The canonical folder an export replaces: @p requested, else @p defaultFolder. A relative one is below the working folder.
     *
     * An error sentence for a folder whose replacement could delete or ship files of a person's: one that is or contains @p project or a
     * content root, one inside their content or inside @p bundle (the editor), a link, and a folder (or a `.partial` / `.previous` sibling
     * of it) that is neither empty nor a package, or that holds @p keyFolder, the person's signing key (empty: `GetExportKeyFolder`). Writes nothing.
     */
    [[nodiscard]] std::expected<Path, String> ResolveExportOutput(const Path& requested, const Path& defaultFolder, const Path& project, const PackagedContentRoots& roots, const Path& bundle,
                                                                  const Path& keyFolder);

    /**
     * @brief The text of the application config @p source with the renderers of the config @p overlay and `mode="Play"`, the rest kept, as
     * `package_app.play_config_of` makes it. Main thread: it reads XML.
     */
    [[nodiscard]] std::expected<String, String> RewritePlayConfig(const Path& source, const Path& overlay);

    /// @p text with `&`, `<` and `>` escaped, for the text of an element of XML or HTML
    [[nodiscard]] String EscapeMarkup(StringView text);

    /// One run of an export: what it says goes to the log, and the partial folder is its own to fill, to put in the output's place or to remove
    class ExportRun {
    public:
        static constexpr int kStepCount = 3;

        /// @p output has passed `ResolveExportOutput`; @p output, @p log and @p cancel outlive the run
        ExportRun(const Path& output, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel);

        [[nodiscard]] const Path& GetPartial() const {
            return _partial;
        }

        void Say(StringView line);

        void Step(int number, StringView name);

        /// An error once the export was cancelled, which ends it at the next file or tool
        [[nodiscard]] ExportOutcome Checkpoint() const;

        /// The tool's exit code; an error for a tool that cannot run
        [[nodiscard]] std::expected<int, String> Tool(Span<const StringView> argv);

        /// `Tool` after a checkpoint; an exit code other than 0 is an error
        [[nodiscard]] ExportOutcome RequireTool(Span<const StringView> argv);

        /// The folder above @p to has to exist
        [[nodiscard]] ExportOutcome Copy(const Path& from, const Path& to);

        /// Makes the folders above @p file
        [[nodiscard]] ExportOutcome WriteText(const Path& file, StringView text);

        /// Removes a left-over partial folder and makes a new one that holds the marker, whose text is @p marker
        [[nodiscard]] ExportOutcome OpenPartial(StringView marker);

        /// Puts the partial folder into the output's place; the package that was there stays when this fails
        [[nodiscard]] ExportOutcome ReplaceOutput();

        /// Removes what is left of the partial folder, writes the result line and gives the script's exit code
        [[nodiscard]] int Finish(const ExportOutcome& made);

    private:
        void Write(StringView text);

        const Path& _output;
        File& _log;
        ExportToolRunner _runTool;
        const std::atomic<bool>& _cancel;
        Path _partial;
        bool _ownsPartial = false;
    };

}  // namespace BECore

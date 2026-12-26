#pragma once

#include <BECore/FileSystem/EditLayer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What the editor runs in. Neither a browser page nor a phone's app can start a process, watch the files of a project or hand the user a file it wrote
    CORE_ENUM(EditorHostKind, uint8_t, Desktop, Browser, Phone)

    /// Where the plain editor, the one that makes games, is downloaded. The one address: what leads a person there reads it here
    inline constexpr StringView kPlainEditorPageUrl = "https://engine.bagiz.dev/editor-macos/";

    /// The host of this build (`Browser` under Emscripten, `Phone` on Android and iOS) unless SetEditorHost chose another
    [[nodiscard]] EditorHostKind GetEditorHost();

    /// For the tests of the browser and phone editors on a desktop. Set it before the panels are made: they ask once, when their asset is prepared
    void SetEditorHost(EditorHostKind host);

    /// Says whether the program ships project templates, for a test; nothing (the default) has the content roots asked
    void SetEditorProjectTemplates(Optional<bool> shipped);

    /// Says whether the engine's Python tools are there, for a test; nothing (the default) has the content roots asked for each script
    void SetEditorEngineTools(Optional<bool> shipped);

    /// Says whether this computer has the program that sends packages (`Export/Upload/CLAUDE.md`), for a test; nothing (the default) has it looked for
    void SetEditorExportUploadTool(Optional<bool> present);

    /// Says whether the program runs from a package that exports by itself (`GetExportPackage`), for a test; nothing (the default) has it asked
    void SetEditorExportPackage(Optional<bool> present);

    /// Whether the program is a package of the editor or a release package of an app, which a developer's checkout is not; read once, the executable's folder does not move
    [[nodiscard]] bool IsEditorSealedPackage();

    /// Says whether the program is such a package, for a test; nothing (the default) has the marker beside the executable asked
    void SetEditorSealedPackage(Optional<bool> sealed);

    /**
     * @brief Whether the host can do what @p commandId asks for; an unavailable command is not offered and its panel is not hosted.
     *
     * The command table stays whole in every host, because the shipped panel assets name these ids and their validator has to know them.
     * An empty or unknown id counts as available. A command of an edit layer is unavailable on a desktop,
     * `project.*` in a program with no `templates/` below a content root, and Export where its script is below none (a package), except in a
     * package that exports by itself. A command of the upload to builds is off on a computer without the program that sends. The service and setup commands of Generate Art are off where the bridge
     * script is below none; the rest of it is then off only in a build with no sockets, which reaches no "My GPU machine" either. `help.getEditor`, the download of the plain editor, is the other side
     * of `project.new`: offered only without it, and then only in a browser or a sealed package (a developer's checkout is not sent to download an editor).
     */
    [[nodiscard]] bool IsEditorCommandAvailable(StringView commandId);

    /// Why the host does not offer @p commandId and what to do instead, or nothing when it does (the rule is `IsEditorCommandAvailable`'s).
    /// A static text, broken with `\n` into lines short enough for a menu
    [[nodiscard]] Optional<StringView> FindEditorCommandUnavailableReason(StringView commandId);

    /// The notice of an editor with an edit layer (a browser's, a phone's): what is kept and what is not, as a window title and one paragraph
    struct ReloadNoticeContent {
        StringView title;
        StringView text;
    };

    /// What the notice says for @p state on this host: Persistent says what is kept, every other state (NotRemembered, and NotApplicable of a desktop test) that nothing is.
    /// A phone has the Persistent text only
    [[nodiscard]] ReloadNoticeContent ReloadNoticeText(EditLayerState state);

    /// The window of an editor whose kept edits were made on another build, or on one it cannot name: Changed and Unknown have a text each; None and Same (the edits are
    /// kept, nothing to warn about) give the plain notice of a Persistent layer
    [[nodiscard]] ReloadNoticeContent BaseNoticeText(EditLayerBaseState state);

    /// Whether the notice is still due
    class ReloadNotice {
    public:
        /// True for the first call with the browser host, or with the phone host and an edit layer; false on every later one, and where there is nothing to say (which leaves it due)
        [[nodiscard]] bool Take(EditorHostKind host);

    private:
        bool _taken = false;
    };

    /// The notice of the process (a page load, a start of the app): a mode switch makes the widgets again and must not show it again
    [[nodiscard]] ReloadNotice& GetReloadNotice();

}  // namespace BECore

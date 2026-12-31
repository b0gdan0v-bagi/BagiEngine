#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class FileSystem;

    /// The name of both files of the list: the one in the engine's `config/` and the person's in the editor's user folder
    inline constexpr StringView kEditorAgentsFileName = "EditorAgents.xml";

    struct EditorAgentKeys {
        /// The key of the chat that runs the person's shell: no agent of the list may take it
        static constexpr auto shell = "shell"_intern;
    };

    inline constexpr size_t kMaxEditorAgentKeyBytes = 32;
    inline constexpr size_t kMaxEditorAgentLabelBytes = 32;

    struct EditorAgentArgument {
        String value;  ///< as written; `ExpandEditorAgentText` puts the address and the hint in
        /// When not empty, the argument is given only to a program whose `--help` prints this text
        String ifHelp;
    };

    CORE_ENUM(EditorAgentSetupPartKind, uint8_t, Command, Comment)

    struct EditorAgentSetupPart {
        EditorAgentSetupPartKind kind = EditorAgentSetupPartKind::Comment;
        String text;  ///< a command is one line that the shell runs; a comment is any number of lines that it does not
    };

    /// What Copy setup gives for an agent started outside the editor, after the export lines the code writes
    struct EditorAgentSetup {
        String label;
        Vector<EditorAgentSetupPart> parts;
    };

    struct EditorAgent {
        PoolString key;
        String label;
        String program;  ///< a bare name, looked up on `PATH`
        Vector<EditorAgentArgument> arguments;
        /// None: Copy setup does not offer the agent
        Optional<EditorAgentSetup> setup;
    };

    /// The entries of the text of an agent list, in file order. A bad entry is left out and adds one line to @p problems that names @p fileName and
    /// the entry's key, or its position when it has none; a text that does not parse is one line and no entry
    [[nodiscard]] Vector<EditorAgent> ParseEditorAgents(StringView text, StringView fileName, Vector<String>& problems);

    /// @p shipped with each entry whose key @p user has replaced as a whole, in its place, and then the new keys of @p user in its order
    [[nodiscard]] Vector<EditorAgent> MergeEditorAgents(Vector<EditorAgent> shipped, Vector<EditorAgent> user);

    /// @p value with `${url}` and, when there is a @p hint, `${hint}` replaced, in one pass: what was put in is not read again. Every other
    /// `${...}` stays as written
    [[nodiscard]] String ExpandEditorAgentText(StringView value, StringView url, Optional<StringView> hint = std::nullopt);

    /// The engine's own list, never that of an app's or a project's layer, since it names the programs the editor starts; empty without content roots
    [[nodiscard]] Path ShippedEditorAgentsFile(const FileSystem& files);

    /// The agents the editor offers: the engine's list with the person's file over it. Main thread only
    class EditorAgentCatalog : public Singleton<EditorAgentCatalog> {
    public:
        /// Reads both files and parses them again when their bytes are others than last time: then each problem is logged and the first one is a
        /// toast. An empty or missing @p userFile is none
        void Refresh(const Path& userFile);

        /// Moves each time the list is parsed again
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

        [[nodiscard]] const Vector<EditorAgent>& GetAgents() const {
            return _agents;
        }

        /// Null when no agent has @p key. Valid until a Refresh moves the version
        [[nodiscard]] const EditorAgent* Find(StringView key) const;

        /// For a test: reads @p file in place of the engine's list; none puts the engine's back
        void SetShippedFile(Optional<Path> file) {
            _shippedFile = std::move(file);
        }

    private:
        struct Source {
            bool found = false;
            Optional<String> bytes;  ///< none for a file that is found and cannot be read

            bool operator==(const Source&) const = default;
        };

        [[nodiscard]] static Source Read(const Path& file);
        [[nodiscard]] static Vector<EditorAgent> Parse(const Source& source, const Path& file, Vector<String>& problems);

        Vector<EditorAgent> _agents;
        Source _shipped;
        Source _user;
        Optional<Path> _shippedFile;
        uint32_t _version = 0;
    };

}  // namespace BECore

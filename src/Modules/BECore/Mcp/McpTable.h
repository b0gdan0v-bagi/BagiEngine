#pragma once

#include <BECore/Mcp/McpAppIdentity.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <expected>

namespace BECore {

    class FileSystem;
    struct McpAppGuide;

    /// How a tool of the table is served
    CORE_ENUM(McpToolRun, uint8_t,
              Call,         ///< the control method of the tool's name
              Guide,        ///< the guide topics of the table, with no editor, or the card of kMcpAppTopic
              Howto,        ///< a search over the recipes of the table, with no editor
              Image,        ///< the control method, whose `png_base64` is answered as an image
              ScriptGuide)  ///< the control method, whose `text` is answered as it is, after the table's script guide when the call names no `type`

    /// An argument the control method names otherwise
    struct McpRename {
        String argument;
        String param;
    };

    /// A text argument the call carries when the client gave none or `null`; its name is the same for the client and the control method (no rename)
    struct McpDefault {
        String param;
        String text;
    };

    /// What a call of one tool needs; its name, description and schema are only listed
    struct McpTool {
        String name;
        McpToolRun run = McpToolRun::Call;
        Vector<McpRename> renames;
        Vector<McpDefault> defaults;
        /// The names of the schema's `properties`, in its order: the only arguments a call may carry
        Vector<String> arguments;
        /// The arguments the schema requires: a `null` one of them is sent, any other `null` argument is left out
        Vector<String> required;
        /// Changes content, so an issued client opens its edit group before it
        bool writes = false;
        /// Splits the history: the group of an issued client is committed before it
        bool endsGroup = false;
        /// The call that likely follows; a successful object answer of a `Call` row carries it as its member `next`. Not listed
        String next;
        /// The member of the answer that must be there, neither `null` nor `false`, for `next` to be added; empty: every success
        String nextWhen;
    };

    /// One `## ` section of a guide topic: what an agent searches for (`howto`) and reads (`guide(topic, recipe)`)
    struct McpRecipe {
        String topic;
        /// The section's name as a slug, unique in its topic
        String recipe;
        String title;
        Vector<String> keywords;
        /// The section with its heading line
        String text;
    };

    /// A topic of the program's own guide (McpAppGuide.h)
    struct McpAppTopic {
        String topic;
        /// What the card of kMcpAppTopic says the topic is about
        String summary;
        String text;
    };

    /// A recipe of the table that a prompt carries into its message
    struct McpPromptRead {
        String topic;
        String recipe;
    };

    /// One prompt of `prompts/list`: a short intro plus the texts of guide recipes, put together when it is asked for
    struct McpPrompt {
        String name;
        String title;
        String description;
        /// The one argument a client may give: the person's own words about the task
        String argument;
        String argumentDescription;
        String intro;
        /// The recipes whose texts follow the intro, in order; every one is a recipe of the table
        Vector<McpPromptRead> reads;
    };

    /**
     * @brief What the editor's MCP server serves: `assets/mcp/editor.json`, generated from the Python tool definitions
     * (tools/control/CLAUDE.md, "The editor's own MCP server").
     *
     * It is the allowlist too: a method that is not a tool of the table is not reachable over MCP. The program's own guide may join the topics and the
     * recipes, never the rest. Immutable once made, so any thread may read it.
     */
    class McpTable : public RefCountedAtomic {
    public:
        /// @p json is the text of the file. The error says which part of it is wrong
        [[nodiscard]] static std::expected<IntrusivePtr<McpTable>, String> Parse(StringView json);

        /**
         * @brief The table of the engine's own `assets`, the lowest layer of the mount point, whatever lies above it
         *
         * A game, a project or a content overlay replaces any other content file, but not this one: a project somebody else made would then add
         * tools or rewrite the guide the person's agent reads. What a project may say is @p identity: the instructions name it in a line of their own.
         *
         * The program's own guide (FindMcpAppGuide) joins the table, its topics and recipes after the engine's. One that does not read is left
         * out whole, with an error line in the log and in GetAppGuideError().
         */
        [[nodiscard]] static std::expected<IntrusivePtr<McpTable>, String> LoadEngine(const FileSystem& fileSystem, const McpAppIdentity& identity = {});

        explicit McpTable(PassKey<McpTable>) {}

        /// The tool called @p name, null for a name that is none
        [[nodiscard]] const McpTool* FindTool(StringView name) const;

        [[nodiscard]] const Vector<McpTool>& GetTools() const {
            return _tools;
        }

        /// The `result` of `tools/list`, as JSON text
        [[nodiscard]] const String& GetToolsListResult() const {
            return _toolsList;
        }

        [[nodiscard]] const String& GetServerName() const {
            return _serverName;
        }

        [[nodiscard]] const String& GetInstructions() const {
            return _instructions;
        }

        /// The identity LoadEngine() was given, what `guide("app")` says of the program; empty for a parsed table
        [[nodiscard]] const McpAppIdentity& GetAppIdentity() const {
            return _appIdentity;
        }

        /// The topics of the program's own guide, in the order of its file
        [[nodiscard]] const Vector<McpAppTopic>& GetAppTopics() const {
            return _appTopics;
        }

        /// Why the program's guide file is left out; empty when it is in or there is none
        [[nodiscard]] const String& GetAppGuideError() const {
            return _appGuideError;
        }

        /// The text of a guide topic, null for a topic that is none
        [[nodiscard]] const String* FindTopic(StringView topic) const;

        /// Every recipe of every topic, in the order of the table; none when the table has no `recipes`
        [[nodiscard]] const Vector<McpRecipe>& GetRecipes() const {
            return _recipes;
        }

        /// The recipe of @p topic whose slug is @p recipe, else whose title is (ASCII case ignored); null for none
        [[nodiscard]] const McpRecipe* FindRecipe(StringView topic, StringView recipe) const;

        /// The prompts of the table, in its order; none when the table has no `prompts`, which is also when the server advertises none
        [[nodiscard]] const Vector<McpPrompt>& GetPrompts() const {
            return _prompts;
        }

        /// The prompt called @p name, null for a name that is none
        [[nodiscard]] const McpPrompt* FindPrompt(StringView name) const;

        /// The `result` of `prompts/list`, as JSON text
        [[nodiscard]] const String& GetPromptsListResult() const {
            return _promptsList;
        }

        /// The line in front of the index a `ScriptGuide` tool answers, which sends to the guide topic of scripts
        [[nodiscard]] const String& GetScriptGuide() const {
            return _scriptGuide;
        }

        /// The names of the topics, `, ` between them
        [[nodiscard]] const String& GetTopicNames() const {
            return _topicNames;
        }

        /// The names of the topics, in the order of the table
        [[nodiscard]] const Vector<String>& GetTopics() const {
            return _topics;
        }

        /// What to do after a refusal with @p code, null for a code with no hint
        [[nodiscard]] const String* FindHint(StringView code) const;

    private:
        struct Text {
            String key;
            String value;
        };

        void AddTopicName(const String& topic);
        void AddAppGuide(McpAppGuide&& guide);

        Vector<McpTool> _tools;
        Vector<Text> _guide;
        Vector<Text> _hints;
        Vector<McpRecipe> _recipes;
        Vector<McpPrompt> _prompts;
        Vector<String> _topics;
        String _toolsList;
        String _promptsList;
        String _topicNames;
        String _serverName;
        String _instructions;
        String _scriptGuide;
        McpAppIdentity _appIdentity;
        Vector<McpAppTopic> _appTopics;
        String _appGuideError;
    };

}  // namespace BECore

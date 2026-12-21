#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// An editor command that a word of a `howto` query names
    struct McpHowtoCommand {
        String id;
        String label;
        /// The call that reads the command: `editor_commands(id="...")`
        String read;
    };

    /// A reflected type that a word of a `howto` query names
    struct McpHowtoType {
        String name;
        /// How the type was found, as `list_types` says: `name`, `field` or `help`
        String match;
        /// The own field of a `field` or `help` match, else empty
        String field;
        /// The call that reads the type: `describe_type(name="...")`, with `fields=["help"]` for a `help` match
        String read;
    };

    /// What the editor adds to the guide's hits of `howto`; both lists may be empty
    struct McpHowtoLive {
        Vector<McpHowtoCommand> commands;
        Vector<McpHowtoType> types;
    };

    /// The most words of a query that are asked of the editor, and the most rows of each kind that are answered
    constexpr size_t kHowtoLiveMaxWords = 3;
    constexpr size_t kHowtoLiveMaxRows = 3;

    /// ASCII only, so that an answer does not depend on a locale and matches the Python server
    [[nodiscard]] char AsciiLower(char c);

    /// Whether @p haystack holds @p word, which is already lower case, ignoring the ASCII case of the haystack
    [[nodiscard]] bool ContainsLowered(StringView haystack, StringView word);

    /**
     * @brief The control request that asks the editor what the words of a `howto` query match
     *
     * One `batch` that goes on after a failed call (a Play run has no `editor_commands`): for each of the first `kHowtoLiveMaxWords` of @p words
     * `editor_commands {query}`, then `list_types {query, limit}` unless the word is longer than a `list_types` query may be. @p words are lower case
     * and made of `[a-z0-9_]` only, as `howto` takes them.
     */
    [[nodiscard]] String MakeHowtoLiveRequest(const Vector<String>& words);

    /**
     * @brief The rows of the control reply to `MakeHowtoLiveRequest(words)`
     *
     * A command is kept when a word of its call is in its `id` or `label` (the palette's own filter takes any subsequence, too loose for a hit).
     * Rows are ranked by how many of the per-word answers hold them, ties by first appearance, and at most `kHowtoLiveMaxRows` of each kind are
     * kept. A reply that cannot be read, a failed call or a row that is not understood gives fewer rows, never an error.
     */
    [[nodiscard]] McpHowtoLive ReadHowtoLive(StringView reply, const Vector<String>& words);

}  // namespace BECore

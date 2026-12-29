#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    /// The editor's own sign-in, in the editor's user folder
    inline constexpr StringView kTodoLoginFile = "todo-login.json";

    /// The longest token the editor keeps; it goes into a header
    inline constexpr size_t kMaxTodoTokenBytes = 512;

    /// The largest sign-in file that is read: a file of three short keys is far below it
    inline constexpr size_t kMaxTodoLoginFileBytes = 16 * 1024;

    /// Why CheckTodoAddress refuses an IPv6 literal
    inline constexpr StringView kTodoIpv6Refusal = "an IPv6 address is not supported: give the server's name or its IPv4 address";

    /// The schemes an address of the store or of its sign-in page may have
    inline constexpr StringView kTodoHttps = "https://";
    inline constexpr StringView kTodoHttp = "http://";

    /// An address split at its origin; the views borrow from the split text
    struct TodoOrigin {
        /// `kTodoHttps` or `kTodoHttp`, whatever the case of the text
        StringView scheme;
        /// `host[:port]` as written
        StringView authority;
        /// As written; an IPv6 literal keeps its brackets
        StringView host;
        /// Empty when there is none
        StringView port;
        /// What follows the authority: empty, or from the first `/`, `?` or `#` on. Nothing in it is checked
        StringView tail;
    };

    /**
     * @brief A secret text that formats as `<token>`, so a log line or an error text that is given the value cannot leak it.
     *
     * The text comes out only through Reveal(), which a request that needs it calls; no other code reads it.
     */
    class TodoSecret {
    public:
        TodoSecret() = default;
        explicit TodoSecret(String text) : _text(std::move(text)) {}

        [[nodiscard]] const String& Reveal() const {
            return _text;
        }

        [[nodiscard]] bool Empty() const {
            return _text.empty();
        }

    private:
        String _text;
    };

    /// The sign-in of a person: where the store is, the token that speaks for them and their name there
    struct TodoLogin {
        String url;
        TodoSecret token;
        String name;
        /// Keys of the file this build does not know, written back with the file
        JsonMemberMap extra;
    };

    template <>
    struct Formatter<TodoSecret> : TextFormatter {
        FormatContext::iterator Format(const TodoSecret&, FormatContext& ctx) const {
            return FormatText("<token>", ctx);
        }
    };

    template <>
    struct Formatter<TodoLogin> : TextFormatter {
        FormatContext::iterator Format(const TodoLogin& login, FormatContext& ctx) const {
            return FormatText(BECore::Format("TodoLogin{{url={}, name={}, token={}}}", login.url, login.name, login.token), ctx);
        }
    };

    /// A token (or the secret of a sign-in code) goes into a header or a body: visible ASCII only, non-empty, within kMaxTodoTokenBytes, so no
    /// blank, control character or line break can end it early
    [[nodiscard]] bool IsTodoHeaderToken(StringView token);

    /// The one reading of where an address goes: none unless the scheme is `http://` or `https://` in any case and the authority is a host
    /// (ASCII letters, digits, `-`, `.`, `_`, or an IPv6 literal in brackets) with an optional port of 1..65535. A user name or a backslash (a
    /// browser reads it as `/`) in the authority is none
    [[nodiscard]] Optional<TodoOrigin> SplitTodoOrigin(StringView text);

    /// `localhost` or `127.0.0.1`, the only hosts a token may reach in clear text
    [[nodiscard]] bool IsTodoThisMachine(StringView host);

    /**
     * @brief The address of the store: `https://host[:port]`, or `http://` to this machine only (`localhost`, `127.0.0.1`), with no path, query,
     * fragment or user name (the rule of `service_address` of `tools/todo/bagitodo_cli.py` less an IPv6 literal, which the HTTP client cannot reach).
     *
     * A token must not cross a network in clear text, nor go to a host the address only seems to name. Blanks around and slashes at the end are
     * dropped and the scheme is lower-cased; the result is the form that is stored and requested. The error is a sentence for the person.
     */
    [[nodiscard]] std::expected<String, String> CheckTodoAddress(StringView url);

    /**
     * @brief Reads `todo-login.json` of @p userDirectory: none when there is no folder or no file, an error sentence for a file that is unusable.
     *
     * Unusable: others can read it (`IsPrivateFile`; the way `mcp-token` is judged, but a sign-in cannot be made anew by itself, so it is refused
     * and not replaced), it does not parse, `url` or `token` is missing or not a text, the address fails CheckTodoAddress or the token has a
     * character a header cannot hold. The sentences name the file, never the token. A UTF-8 byte order mark is skipped.
     */
    [[nodiscard]] std::expected<Optional<TodoLogin>, String> ReadTodoLogin(const Path& userDirectory);

    /// Writes @p login to `todo-login.json` of @p userDirectory, readable by the user alone (`WritePrivateFile`), with the unknown keys back
    /// and the same checks of the address and the token as the reader
    [[nodiscard]] std::expected<void, String> WriteTodoLogin(const Path& userDirectory, const TodoLogin& login);

    /// Where `todo.py login` saves its file, from the value of an environment variable by name (empty is unset): `$TODO_LOGIN_FILE`, else
    /// `$XDG_CONFIG_HOME/bagitodo/login.json`, else `<home>/.config/bagitodo/login.json`; empty when there is no home
    [[nodiscard]] Path ResolveTodoCliLoginPath(FunctionRef<StringView(StringView)> variable);

    /**
     * @brief The sign-in `todo.py login` saved (the same `url`, `token` and `name`), for the caller to store with WriteTodoLogin: none when
     * there is no file, an error sentence for a file that is unusable (the caller tells the two apart).
     *
     * @p overridePath names the file (a test); empty looks where ResolveTodoCliLoginPath says, in the process environment. It never writes, and
     * never reads a checkout's `.env`: that token belongs to the checkout and its areas, not to the person.
     */
    [[nodiscard]] std::expected<Optional<TodoLogin>, String> ImportTodoCliLogin(const Path& overridePath);

}  // namespace BECore

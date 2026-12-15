#include "TodoLogin.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kHttps = "https://";
        constexpr StringView kHttp = "http://";
        constexpr StringView kLoginFileVariable = "TODO_LOGIN_FILE";
        constexpr StringView kXdgConfigVariable = "XDG_CONFIG_HOME";
        constexpr StringView kHomeVariable = "HOME";
        constexpr StringView kWindowsHomeVariable = "USERPROFILE";
        constexpr StringView kCliLoginFolder = ".config";
        constexpr StringView kCliLoginPath = "bagitodo/login.json";
        constexpr int kMaxPort = 65535;
        constexpr size_t kMaxPortDigits = 5;
        constexpr int kWriteIndent = 2;

        constexpr StringView kAddressRule = "the address must be https://host[:port], or http://localhost for a store on this machine, with no path";

        char Lower(char symbol) {
            return symbol >= 'A' && symbol <= 'Z' ? static_cast<char>(symbol - 'A' + 'a') : symbol;
        }

        bool StartsWithNoCase(StringView text, StringView lowerPrefix) {
            for (size_t i = 0; i < lowerPrefix.size(); ++i) {
                if (Lower(text[i]) != lowerPrefix[i]) {
                    return false;
                }
            }
            return true;
        }

        bool IsHostCharacter(char symbol) {
            return (symbol >= 'a' && symbol <= 'z') || (symbol >= '0' && symbol <= '9') || symbol == '-' || symbol == '.' || symbol == '_';
        }

        bool IsPort(StringView text) {
            if (text.empty() || text.size() > kMaxPortDigits) {
                return false;
            }
            int value = 0;
            for (const char symbol : text) {
                if (symbol < '0' || symbol > '9') {
                    return false;
                }
                value = value * 10 + (symbol - '0');
            }
            return value >= 1 && value <= kMaxPort;
        }

        /// The authority of an address as the host (lower case, brackets of an IPv6 literal kept) and an optional port; false for a text that is neither
        bool SplitAuthority(StringView authority, String& host, StringView& port) {
            host.clear();
            port = {};
            StringView name = authority;
            if (authority.starts_with('[')) {
                const size_t close = authority.find(']');
                if (close == StringView::npos) {
                    return false;
                }
                for (const char symbol : authority.substr(1, close - 1)) {
                    const bool hex = (symbol >= '0' && symbol <= '9') || (Lower(symbol) >= 'a' && Lower(symbol) <= 'f');
                    if (!hex && symbol != ':' && symbol != '.') {
                        return false;
                    }
                }
                name = authority.substr(0, close + 1);
                const StringView rest = authority.substr(close + 1);
                if (!rest.empty()) {
                    if (rest.size() < 2 || rest.front() != ':') {
                        return false;
                    }
                    port = rest.substr(1);
                }
                for (const char symbol : name) {
                    host += Lower(symbol);
                }
                return name.size() > 2 && (port.empty() || IsPort(port));
            }
            const size_t colon = authority.find(':');
            if (colon != StringView::npos) {
                name = authority.substr(0, colon);
                port = authority.substr(colon + 1);
            }
            for (const char symbol : name) {
                if (!IsHostCharacter(Lower(symbol))) {
                    return false;
                }
                host += Lower(symbol);
            }
            return !name.empty() && (colon == StringView::npos || IsPort(port));
        }

        bool IsThisMachine(StringView host) {
            return host == "localhost" || host == "127.0.0.1";
        }

        /// A token goes into a header: visible ASCII only, so no blank, control character or line break can end it early
        bool IsHeaderToken(StringView token) {
            if (token.empty() || token.size() > kMaxTodoTokenBytes) {
                return false;
            }
            for (const char symbol : token) {
                if (symbol <= ' ' || symbol >= 0x7F) {
                    return false;
                }
            }
            return true;
        }

        std::expected<void, String> CheckToken(StringView token, StringView fileName) {
            if (!IsHeaderToken(token)) {
                return std::unexpected(Format("{}: the token is empty, too long or has a character a request cannot carry", fileName));
            }
            return {};
        }

        /// The sign-in a text holds; the errors name @p fileName and never quote the text
        std::expected<TodoLogin, String> ParseLogin(StringView text, StringView fileName, bool keepUnknown) {
            JsonTape tape;
            if (const auto parsed = tape.Parse(WithoutTodoBom(text)); !parsed) {
                return std::unexpected(Format("{} is no JSON: {} at offset {}", fileName, parsed.error().message, parsed.error().offset));
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::unexpected(Format("{} holds no JSON object", fileName));
            }
            TodoLogin login;
            const Optional<String> url = GetParamString(root, "url");
            if (!url) {
                return std::unexpected(Format("{}: `url` is missing or no text", fileName));
            }
            auto address = CheckTodoAddress(*url);
            if (!address) {
                return std::unexpected(Format("{}: {}", fileName, address.error()));
            }
            login.url = std::move(*address);
            Optional<String> token = GetParamString(root, "token");
            if (!token) {
                return std::unexpected(Format("{}: `token` is missing or no text", fileName));
            }
            if (auto checked = CheckToken(*token, fileName); !checked) {
                return std::unexpected(std::move(checked.error()));
            }
            login.token = TodoSecret(std::move(*token));
            if (const Optional<JsonView> name = FindParam(root, "name"); name) {
                if (!name->IsString()) {
                    return std::unexpected(Format("{}: `name` is no text", fileName));
                }
                name->ReadText(login.name);
                login.name = String(CutTodoText(login.name, kMaxTodoLabelBytes));
            }
            if (keepUnknown) {
                login.extra.Assign(root, {"url", "token", "name"});
            }
            return login;
        }

        String LoginText(const TodoLogin& login) {
            JsonMemberMap members = login.extra;
            members.SetWith("url", [&](JsonWriter& writer) { writer.Value(StringView(login.url)); });
            members.SetWith("token", [&](JsonWriter& writer) { writer.Value(StringView(login.token.Reveal())); });
            members.SetWith("name", [&](JsonWriter& writer) { writer.Value(StringView(login.name)); });
            String text;
            JsonWriter writer(text, kWriteIndent);
            members.Write(writer);
            text += '\n';
            return text;
        }

    }  // namespace

    std::expected<String, String> CheckTodoAddress(StringView url) {
        constexpr StringView kBlanks = " \t\r\n";
        const size_t first = url.find_first_not_of(kBlanks);
        if (first == StringView::npos) {
            return std::unexpected(String(kAddressRule));
        }
        url = url.substr(first, url.find_last_not_of(kBlanks) - first + 1);
        while (url.ends_with('/')) {
            url.remove_suffix(1);
        }

        StringView scheme;
        StringView rest;
        for (const StringView candidate : {kHttps, kHttp}) {
            if (url.size() > candidate.size() && StartsWithNoCase(url, candidate)) {
                scheme = candidate;
                rest = url.substr(candidate.size());
                break;
            }
        }
        // A path, query, fragment or user name would let the address say one host and mean another; a control character or blank is no address
        const auto forbidden = [](char symbol) { return symbol == '/' || symbol == '?' || symbol == '#' || symbol == '@' || symbol == '\\' || symbol <= ' ' || symbol >= 0x7F; };
        String host;
        StringView port;
        if (scheme.empty() || std::any_of(rest.begin(), rest.end(), forbidden) || !SplitAuthority(rest, host, port)) {
            return std::unexpected(String(kAddressRule));
        }
        if (scheme == kHttp && !IsThisMachine(host)) {
            return std::unexpected(String("a token must not cross a network in clear text: use https://, or http://localhost for a store on this machine"));
        }
        String address(scheme);
        address += host;
        if (!port.empty()) {
            address += ':';
            address.append(port.data(), port.size());
        }
        return address;
    }

    std::expected<Optional<TodoLogin>, String> ReadTodoLogin(const Path& userDirectory) {
        if (userDirectory.Empty()) {
            return Optional<TodoLogin>();
        }
        const Path file = userDirectory / kTodoLoginFile;
        if (!GetFileInfo(file.View())) {
            return Optional<TodoLogin>();
        }
        if (!IsPrivateFile(file.View())) {
            return std::unexpected(Format("{} can be read by other users: make it readable by you alone (chmod 600), or sign in again", kTodoLoginFile));
        }
        const auto text = ReadTextFile(file.View(), kMaxTodoLoginFileBytes);
        if (!text) {
            return std::unexpected(Format("{} cannot be read", kTodoLoginFile));
        }
        auto login = ParseLogin(*text, kTodoLoginFile, true);
        if (!login) {
            return std::unexpected(std::move(login.error()));
        }
        return Optional<TodoLogin>(std::move(*login));
    }

    std::expected<void, String> WriteTodoLogin(const Path& userDirectory, const TodoLogin& login) {
        if (userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the sign-in in"));
        }
        const auto address = CheckTodoAddress(login.url);
        if (!address) {
            return std::unexpected(address.error());
        }
        if (auto checked = CheckToken(login.token.Reveal(), kTodoLoginFile); !checked) {
            return checked;
        }
        TodoLogin stored = login;
        stored.url = *address;
        const Path file = userDirectory / kTodoLoginFile;
        return WritePrivateFile(file.View(), LoginText(stored));
    }

    Path ResolveTodoCliLoginPath(FunctionRef<StringView(StringView)> variable) {
        const StringView home = [&] {
            const StringView posix = variable(kHomeVariable);
            return posix.empty() ? variable(kWindowsHomeVariable) : posix;
        }();
        const auto expand = [&](StringView text) -> Path {
            if (text.starts_with("~/") && !home.empty()) {
                return Path(home) / text.substr(2);
            }
            return Path(text);
        };
        if (const StringView file = variable(kLoginFileVariable); !file.empty()) {
            return expand(file);
        }
        if (const StringView config = variable(kXdgConfigVariable); !config.empty()) {
            return expand(config) / kCliLoginPath;
        }
        if (home.empty()) {
            return {};
        }
        return Path(home) / kCliLoginFolder / kCliLoginPath;
    }

    std::expected<TodoLogin, String> ImportTodoCliLogin(const Path& overridePath) {
        Path file = overridePath;
        if (file.Empty()) {
            HashMap<String, String> values;
            for (const StringView name : {kLoginFileVariable, kXdgConfigVariable, kHomeVariable, kWindowsHomeVariable}) {
                if (const char* value = SDL_getenv(String(name).c_str())) {
                    values[String(name)] = value;
                }
            }
            const auto lookup = [&values](StringView name) -> StringView {
                const auto found = values.find(String(name));
                return found == values.end() ? StringView() : StringView(found->second);
            };
            file = ResolveTodoCliLoginPath(lookup);
        }
        if (file.Empty() || !GetFileInfo(file.View())) {
            return std::unexpected(String("there is no sign-in of todo.py yet: run `todo.py login https://<the todo address>` in a terminal first"));
        }
        const auto text = ReadTextFile(file.View(), kMaxTodoLoginFileBytes);
        if (!text) {
            return std::unexpected(String("the sign-in file of todo.py cannot be read"));
        }
        return ParseLogin(*text, "the sign-in file of todo.py", false);
    }

}  // namespace BECore

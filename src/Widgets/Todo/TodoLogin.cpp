#include "TodoLogin.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kLoginFileVariable = "TODO_LOGIN_FILE";
        constexpr StringView kXdgConfigVariable = "XDG_CONFIG_HOME";
        constexpr StringView kHomeVariable = "HOME";
        constexpr StringView kWindowsHomeVariable = "USERPROFILE";
        constexpr StringView kCliLoginFolder = ".config";
        constexpr StringView kCliLoginPath = "bagitodo/login.json";
        constexpr int kWriteIndent = 2;

        constexpr StringView kAddressRule = "the address must be https://host[:port], or http://localhost for a store on this machine, with no path";

        bool IsUrlHostCharacter(char symbol) {
            return AsciiText::IsHostCharacter(symbol) || symbol == '_';
        }

        bool IsIpv6Character(char symbol) {
            return AsciiText::IsHexDigit(symbol) || symbol == ':' || symbol == '.';
        }

        /// The length of the host that starts @p authority; 0 when it starts with none
        size_t MeasureHost(StringView authority) {
            if (authority.starts_with('[')) {
                const size_t close = authority.find(']');
                if (close == StringView::npos) {
                    return 0;
                }
                const StringView literal = authority.substr(1, close - 1);
                return !literal.empty() && std::all_of(literal.begin(), literal.end(), IsIpv6Character) ? close + 1 : 0;
            }
            const StringView name = authority.substr(0, authority.find(':'));
            return std::all_of(name.begin(), name.end(), IsUrlHostCharacter) ? name.size() : 0;
        }

        std::expected<void, String> CheckToken(StringView token, StringView fileName) {
            if (!IsTodoHeaderToken(token)) {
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

    bool IsTodoHeaderToken(StringView token) {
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

    Optional<TodoOrigin> SplitTodoOrigin(StringView text) {
        TodoOrigin origin;
        if (AsciiText::StartsWithIgnoreCase(text, kTodoHttps)) {
            origin.scheme = kTodoHttps;
        } else if (AsciiText::StartsWithIgnoreCase(text, kTodoHttp)) {
            origin.scheme = kTodoHttp;
        } else {
            return std::nullopt;
        }
        const StringView rest = text.substr(origin.scheme.size());
        origin.authority = rest.substr(0, rest.find_first_of("/?#"));
        origin.tail = rest.substr(origin.authority.size());
        const size_t hostLength = MeasureHost(origin.authority);
        if (hostLength == 0) {
            return std::nullopt;
        }
        origin.host = origin.authority.substr(0, hostLength);
        if (const StringView after = origin.authority.substr(hostLength); !after.empty()) {
            if (after.front() != ':' || !AsciiText::IsPort(after.substr(1))) {
                return std::nullopt;
            }
            origin.port = after.substr(1);
        }
        return origin;
    }

    bool IsTodoThisMachine(StringView host) {
        return AsciiText::EqualsIgnoreCase(host, "localhost") || host == "127.0.0.1";
    }

    std::expected<String, String> CheckTodoAddress(StringView url) {
        url = AsciiText::TrimWhitespace(url);
        while (url.ends_with('/')) {
            url.remove_suffix(1);
        }
        const Optional<TodoOrigin> origin = SplitTodoOrigin(url);
        // A path, query or fragment would let the address say one host and mean another
        if (!origin || !origin->tail.empty()) {
            return std::unexpected(String(kAddressRule));
        }
        if (origin->scheme == kTodoHttp && !IsTodoThisMachine(origin->host)) {
            return std::unexpected(String("a token must not cross a network in clear text: use https://, or http://localhost for a store on this machine"));
        }
        String address(origin->scheme);
        address += AsciiText::ToLowerString(origin->host);
        if (!origin->port.empty()) {
            address += ':';
            address.append(origin->port.data(), origin->port.size());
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

    std::expected<Optional<TodoLogin>, String> ImportTodoCliLogin(const Path& overridePath) {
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
            return Optional<TodoLogin>();
        }
        const auto text = ReadTextFile(file.View(), kMaxTodoLoginFileBytes);
        if (!text) {
            return std::unexpected(String("the sign-in file of todo.py cannot be read"));
        }
        auto login = ParseLogin(*text, "the sign-in file of todo.py", false);
        if (!login) {
            return std::unexpected(std::move(login.error()));
        }
        return Optional<TodoLogin>(std::move(*login));
    }

}  // namespace BECore

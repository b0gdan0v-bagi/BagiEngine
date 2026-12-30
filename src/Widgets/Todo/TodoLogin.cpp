#include "TodoLogin.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/File/HomeFolder.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/Todo/SignInFile.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kLoginFileVariable = "TODO_LOGIN_FILE";
        constexpr StringView kXdgConfigVariable = "XDG_CONFIG_HOME";
        constexpr StringView kCliLoginFolder = ".config";
        constexpr StringView kCliLoginPath = "bagitodo/login.json";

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

        /// The sign-in a text holds; the errors name @p fileName and never quote the text
        std::expected<TodoLogin, String> ParseLogin(StringView text, StringView fileName, bool keepUnknown) {
            JsonTape tape;
            if (const auto parsed = tape.Parse(Utf8::WithoutByteOrderMark(text)); !parsed) {
                return std::unexpected(Format("{} is no JSON: {} at offset {}", fileName, parsed.error().message, parsed.error().offset));
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::unexpected(Format("{} holds no JSON object", fileName));
            }
            auto keys = ReadSignInKeys(root, fileName, &CheckTodoAddress);
            if (!keys) {
                return std::unexpected(std::move(keys.error()));
            }
            TodoLogin login;
            login.url = std::move(keys->url);
            login.token = std::move(keys->token);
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
        // The HTTP client takes a name or an IPv4 address; refused here, a sign-in does not fail at its first request
        if (origin->host.starts_with('[')) {
            return std::unexpected(String(kTodoIpv6Refusal));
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
        const auto text = ReadSignInFile(userDirectory, kTodoLoginFile, kMaxTodoLoginFileBytes);
        if (!text) {
            return std::unexpected(text.error());
        }
        if (!*text) {
            return Optional<TodoLogin>();
        }
        auto login = ParseLogin(**text, kTodoLoginFile, true);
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
        if (auto checked = CheckSignInToken(login.token.Reveal(), kTodoLoginFile); !checked) {
            return checked;
        }
        JsonMemberMap members = login.extra;
        members.SetWith("name", [&](JsonWriter& writer) { writer.Value(StringView(login.name)); });
        return WriteSignInFile(userDirectory, kTodoLoginFile, std::move(members), *address, login.token);
    }

    Path ResolveTodoCliLoginPath(FunctionRef<StringView(StringView)> variable) {
        const Path home = HomeFolder(variable);
        if (const StringView file = variable(kLoginFileVariable); !file.empty()) {
            return ExpandHome(file, home);
        }
        if (const StringView config = variable(kXdgConfigVariable); !config.empty()) {
            return ExpandHome(config, home) / kCliLoginPath;
        }
        if (home.Empty()) {
            return {};
        }
        return home / kCliLoginFolder / kCliLoginPath;
    }

    std::expected<Optional<TodoLogin>, String> ImportTodoCliLogin(const Path& overridePath) {
        Path file = overridePath;
        if (file.Empty()) {
            const TodoEnvironment environment({kLoginFileVariable, kXdgConfigVariable});
            file = ResolveTodoCliLoginPath(environment);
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

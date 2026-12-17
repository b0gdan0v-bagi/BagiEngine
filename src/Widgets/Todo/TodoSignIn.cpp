#include "TodoSignIn.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kHttps = "https://";
        constexpr StringView kHttp = "http://";
        constexpr StringView kNotUnderstood = "the answer of the store is not understood";
        constexpr char kVisibleFirst = '!';
        constexpr char kVisibleLast = '~';
        constexpr size_t kMaxPortDigits = 5;
        constexpr int kMaxPort = 65535;
        constexpr char kReplacementForControl = ' ';
        constexpr int kHttpOk = 200;

        bool StartsWithNoCase(StringView text, StringView lowerPrefix) {
            if (text.size() < lowerPrefix.size()) {
                return false;
            }
            for (size_t i = 0; i < lowerPrefix.size(); ++i) {
                if (LowerTodoAscii(text[i]) != lowerPrefix[i]) {
                    return false;
                }
            }
            return true;
        }

        bool EqualsNoCase(StringView left, StringView right) {
            if (left.size() != right.size()) {
                return false;
            }
            for (size_t i = 0; i < left.size(); ++i) {
                if (LowerTodoAscii(left[i]) != LowerTodoAscii(right[i])) {
                    return false;
                }
            }
            return true;
        }

        /// A code is read by a person: printable ASCII with no blank, so nothing is hidden in it and a copy is the same text
        bool IsPlainCode(StringView code) {
            if (code.empty() || code.size() > kMaxTodoSignInCodeBytes) {
                return false;
            }
            return std::all_of(code.begin(), code.end(), [](char symbol) { return symbol >= kVisibleFirst && symbol <= kVisibleLast; });
        }

        /// A non-JSON answer, one that is no object and a BOM-led one are read by the same rule as the store's other answers
        bool OpenObject(StringView body, JsonTape& tape) {
            return tape.Parse(WithoutTodoBom(body)) && JsonView(tape, 0).IsObject();
        }

        String Missing(StringView key) {
            return Format("the answer of the store has no usable `{}`", key);
        }

        /// The person's name as the store gave it: control characters as blanks, cut at a character, trimmed; "unknown" when nothing is left
        String CleanName(StringView raw) {
            String name(CutTodoText(raw, kMaxTodoLabelBytes));
            for (char& symbol : name) {
                if (static_cast<unsigned char>(symbol) < ' ' || symbol == '\x7F') {
                    symbol = kReplacementForControl;
                }
            }
            const StringView trimmed = TrimTodoText(name);
            return trimmed.empty() ? String(kTodoSignInUnknownName) : String(trimmed);
        }

        bool IsHostText(StringView host) {
            if (host.empty()) {
                return false;
            }
            return std::all_of(host.begin(), host.end(), [](char symbol) {
                const char lower = LowerTodoAscii(symbol);
                return (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == '-' || lower == '.' || lower == '_';
            });
        }

        bool IsPortText(StringView port) {
            if (port.empty() || port.size() > kMaxPortDigits) {
                return false;
            }
            int value = 0;
            for (const char symbol : port) {
                if (symbol < '0' || symbol > '9') {
                    return false;
                }
                value = value * 10 + (symbol - '0');
            }
            return value >= 1 && value <= kMaxPort;
        }

        /// The scheme and the authority (`host[:port]`) of an address that has them in the shape the checks above allow
        struct Origin {
            StringView scheme;
            StringView authority;
            StringView host;
        };

        /// @p text split into scheme and authority, for a text that has a plain `https://` or `http://` scheme and an authority of a host and an
        /// optional port, with no user name, no bracket and no backslash (a browser reads `\` as `/`)
        Optional<Origin> SplitOrigin(StringView text) {
            Origin origin;
            StringView rest;
            if (StartsWithNoCase(text, kHttps)) {
                origin.scheme = kHttps;
            } else if (StartsWithNoCase(text, kHttp)) {
                origin.scheme = kHttp;
            } else {
                return std::nullopt;
            }
            rest = text.substr(origin.scheme.size());
            origin.authority = rest.substr(0, std::min(rest.size(), rest.find_first_of("/?#")));
            if (origin.authority.empty() || origin.authority.find_first_of("@\\[") != StringView::npos) {
                return std::nullopt;
            }
            const size_t colon = origin.authority.find(':');
            origin.host = origin.authority.substr(0, colon);
            if (!IsHostText(origin.host) || (colon != StringView::npos && !IsPortText(origin.authority.substr(colon + 1)))) {
                return std::nullopt;
            }
            return origin;
        }

        bool IsThisMachine(StringView host) {
            return EqualsNoCase(host, "localhost") || host == "127.0.0.1";
        }

    }  // namespace

    String MakeTodoLoginStartBody(StringView host) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("host", host);
        writer.EndObject();
        return text;
    }

    String MakeTodoLoginPollBody(const TodoSecret& secret) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("secret", StringView(secret.Reveal()));
        writer.EndObject();
        return text;
    }

    std::expected<TodoDeviceCode, String> ParseTodoLoginStart(StringView body) {
        JsonTape tape;
        if (!OpenObject(body, tape)) {
            return std::unexpected(String(kNotUnderstood));
        }
        const JsonView root(tape, 0);
        TodoDeviceCode answer;

        Optional<String> code = GetParamString(root, "code");
        if (!code || !IsPlainCode(*code)) {
            return std::unexpected(Missing("code"));
        }
        answer.code = std::move(*code);

        Optional<String> page = GetParamString(root, "url");
        if (!page) {
            return std::unexpected(Missing("url"));
        }
        answer.page = std::move(*page);

        Optional<String> secret = GetParamString(root, "secret");
        if (!secret || !IsTodoHeaderToken(*secret)) {
            return std::unexpected(Missing("secret"));
        }
        answer.secret = TodoSecret(std::move(*secret));

        const Optional<double> expiresIn = GetParamNumber(root, "expiresIn");
        if (!expiresIn) {
            return std::unexpected(Missing("expiresIn"));
        }
        answer.expiresIn = std::clamp(*expiresIn, kTodoSignInMinLifeSeconds, kTodoSignInMaxLifeSeconds);

        const Optional<double> interval = GetParamNumber(root, "interval");
        answer.interval = std::clamp(interval ? *interval : kTodoSignInDefaultIntervalSeconds, kTodoSignInMinIntervalSeconds, kTodoSignInMaxIntervalSeconds);
        return answer;
    }

    TodoLoginPoll ParseTodoLoginPoll(int status, StringView body) {
        TodoLoginPoll poll;
        if (status != kHttpOk) {
            poll.text = ParseTodoRefusal(body);
            if (poll.text.empty()) {
                poll.text = Format("the store answered {}", status);
            }
            return poll;
        }
        JsonTape tape;
        if (!OpenObject(body, tape)) {
            poll.text = String(kNotUnderstood);
            return poll;
        }
        const JsonView root(tape, 0);
        const Optional<String> state = GetParamString(root, "status");
        if (state && *state == "pending") {
            poll.kind = TodoLoginPollKind::Pending;
            return poll;
        }
        Optional<String> token = GetParamString(root, "token");
        if (!token || token->empty()) {
            poll.text = String(kNotUnderstood);
            return poll;
        }
        if (!IsTodoHeaderToken(*token)) {
            poll.text = "the token the store sent cannot be used";
            return poll;
        }
        poll.kind = TodoLoginPollKind::Allowed;
        poll.token = TodoSecret(std::move(*token));
        const Optional<String> name = GetParamString(root, "name");
        poll.name = CleanName(name ? StringView(*name) : StringView());
        return poll;
    }

    TodoLoginPageTrust ClassifyTodoLoginPage(StringView page, StringView address) {
        if (page.empty() || page.size() > kMaxTodoSignInPageBytes) {
            return TodoLoginPageTrust::Hidden;
        }
        if (!std::all_of(page.begin(), page.end(), [](char symbol) { return symbol >= kVisibleFirst && symbol <= kVisibleLast; })) {
            return TodoLoginPageTrust::Hidden;
        }
        const Optional<Origin> origin = SplitOrigin(page);
        if (!origin) {
            return TodoLoginPageTrust::Hidden;
        }
        if (origin->scheme == kHttp && !IsThisMachine(origin->host)) {
            return TodoLoginPageTrust::Hidden;
        }
        const Optional<Origin> store = SplitOrigin(address);
        const bool own = store && store->authority.size() == address.size() - store->scheme.size() && EqualsNoCase(store->scheme, origin->scheme) && EqualsNoCase(store->authority, origin->authority);
        return own ? TodoLoginPageTrust::Open : TodoLoginPageTrust::Shown;
    }

    void TodoSignInFlow::Enter(TodoSignInPhase phase, String text) {
        _phase = phase;
        _text = std::move(text);
        ++_version;
    }

    void TodoSignInFlow::DropSecrets() {
        _secret = TodoSecret();
        _code.clear();
        _page.clear();
        _openPage = false;
    }

    String TodoSignInFlow::Safe(StringView text) const {
        if (!_secret.Empty() && text.find(StringView(_secret.Reveal())) != StringView::npos) {
            return "the store sent a text that is not shown";
        }
        return String(text);
    }

    void TodoSignInFlow::Fail(const String& text) {
        String sentence = Safe(Format("Sign-in failed: {}", text));
        DropSecrets();
        _login = TodoLogin();
        Enter(TodoSignInPhase::Failed, std::move(sentence));
    }

    std::expected<void, String> TodoSignInFlow::Begin(StringView address) {
        if (IsRunning()) {
            return std::unexpected(String("A sign-in is already running"));
        }
        auto checked = CheckTodoAddress(address);
        if (!checked) {
            return std::unexpected(std::move(checked.error()));
        }
        DropSecrets();
        _login = TodoLogin();
        _address = std::move(*checked);
        Enter(TodoSignInPhase::Starting, "Asking the store for a sign-in code...");
        return {};
    }

    void TodoSignInFlow::OnStarted(int status, StringView body, double now) {
        if (_phase != TodoSignInPhase::Starting) {
            return;
        }
        if (status != kHttpOk) {
            String detail = ParseTodoRefusal(body);
            Fail(detail.empty() ? Format("the store answered {}", status) : detail);
            return;
        }
        auto parsed = ParseTodoLoginStart(body);
        if (!parsed) {
            Fail(parsed.error());
            return;
        }
        const TodoLoginPageTrust trust = ClassifyTodoLoginPage(parsed->page, _address);
        _secret = std::move(parsed->secret);
        _code = std::move(parsed->code);
        _page = trust == TodoLoginPageTrust::Hidden ? String() : std::move(parsed->page);
        _openPage = trust == TodoLoginPageTrust::Open;
        _interval = parsed->interval;
        _expiresAt = now + parsed->expiresIn;
        _nextPollAt = now + _interval;
        switch (trust) {
            case TodoLoginPageTrust::Open:
                Enter(TodoSignInPhase::Waiting, "Allow the code on the store's page to sign in.");
                break;
            case TodoLoginPageTrust::Shown:
                Enter(TodoSignInPhase::Waiting, "The page is not of the store's own address and is not opened: allow the code there only if you trust it.");
                break;
            case TodoLoginPageTrust::Hidden:
                Enter(TodoSignInPhase::Waiting, "The page the store named is not trusted and is not shown: open the store's own page in a browser and allow the code.");
                break;
        }
    }

    bool TodoSignInFlow::ShouldPoll(double now) const {
        return _phase == TodoSignInPhase::Waiting && now >= _nextPollAt && now < _expiresAt;
    }

    void TodoSignInFlow::OnPollSent() {
        if (_phase == TodoSignInPhase::Waiting) {
            Enter(TodoSignInPhase::Polling, _text);
        }
    }

    void TodoSignInFlow::OnPolled(int status, StringView body, double now) {
        if (_phase != TodoSignInPhase::Polling) {
            return;
        }
        TodoLoginPoll poll = ParseTodoLoginPoll(status, body);
        switch (poll.kind) {
            case TodoLoginPollKind::Pending:
                if (now >= _expiresAt) {
                    Fail("the code expired before it was allowed");
                } else {
                    _nextPollAt = now + _interval;
                    Enter(TodoSignInPhase::Waiting, _text);
                }
                break;
            case TodoLoginPollKind::Allowed: {
                _login = TodoLogin();
                _login.url = _address;
                _login.token = std::move(poll.token);
                _login.name = poll.name;
                DropSecrets();
                Enter(TodoSignInPhase::Done, Format("Signed in as {}.", poll.name));
                break;
            }
            case TodoLoginPollKind::Failed:
                Fail(poll.text);
                break;
        }
    }

    void TodoSignInFlow::OnTransportFailure(StringView text) {
        if (!IsRunning()) {
            return;
        }
        const StringView shown = TrimTodoText(CutTodoText(text, kMaxTodoRefusalBytes));
        Fail(shown.empty() ? String("the store did not answer") : String(shown));
    }

    void TodoSignInFlow::Expire(double now) {
        if (_phase == TodoSignInPhase::Waiting && now >= _expiresAt) {
            Fail("the code expired before it was allowed");
        }
    }

    void TodoSignInFlow::Cancel() {
        if (!IsRunning()) {
            return;
        }
        DropSecrets();
        _login = TodoLogin();
        Enter(TodoSignInPhase::Cancelled, "Sign-in cancelled.");
    }

    Optional<TodoLogin> TodoSignInFlow::TakeLogin() {
        if (_phase != TodoSignInPhase::Done || _login.token.Empty()) {
            return std::nullopt;
        }
        Optional<TodoLogin> taken(std::move(_login));
        _login = TodoLogin();
        return taken;
    }

    void TodoSignInFlow::OnSaveFailed(StringView text) {
        if (_phase != TodoSignInPhase::Done) {
            return;
        }
        const StringView shown = TrimTodoText(CutTodoText(text, kMaxTodoRefusalBytes));
        Fail(Format("the sign-in could not be saved: {}", shown.empty() ? StringView("the file could not be written") : shown));
    }

    void TodoSignInFlow::OnPageOpened() {
        _openPage = false;
    }

    String TodoSignInFlow::MakePollBody() const {
        if (_phase != TodoSignInPhase::Waiting && _phase != TodoSignInPhase::Polling) {
            return {};
        }
        return MakeTodoLoginPollBody(_secret);
    }

}  // namespace BECore

#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Todo/TodoLogin.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The two endpoints of the device code flow of the service (`login()` of `tools/todo/bagitodo_cli.py`); neither takes a token
    inline constexpr StringView kTodoLoginStartPath = "/api/v1/login/start";
    inline constexpr StringView kTodoLoginPollPath = "/api/v1/login/poll";

    /// What the service is told about this machine; the CLI sends the machine's name, the editor has no host-name facility
    inline constexpr StringView kTodoSignInHostLabel = "Bagi editor";

    /// The code is shown to a person and typed or compared by eye: a long one is no code
    inline constexpr size_t kMaxTodoSignInCodeBytes = 32;
    /// The page's address that is shown and opened
    inline constexpr size_t kMaxTodoSignInPageBytes = 512;

    /// The poll interval when the answer names none (the CLI's `get("interval", 3)`) and the range the answer's one is held to
    inline constexpr double kTodoSignInDefaultIntervalSeconds = 3.0;
    inline constexpr double kTodoSignInMinIntervalSeconds = 1.0;
    inline constexpr double kTodoSignInMaxIntervalSeconds = 30.0;
    /// The life of a code: shorter is no time to sign in, longer would poll for a service's mistake
    inline constexpr double kTodoSignInMinLifeSeconds = 30.0;
    inline constexpr double kTodoSignInMaxLifeSeconds = 1800.0;

    /// The name of a person the store did not give
    inline constexpr StringView kTodoSignInUnknownName = "unknown";

    /// What `login/start` answered: the code a person allows on the page, and the secret only this editor holds to ask for the token
    struct TodoDeviceCode {
        String code;
        /// The page's address as the store wrote it; ClassifyTodoLoginPage says whether it may be shown or opened
        String page;
        TodoSecret secret;
        /// Seconds the code lives and seconds between two polls, both inside the ranges above
        double expiresIn = 0;
        double interval = kTodoSignInDefaultIntervalSeconds;
    };

    /// What one `login/poll` answered
    CORE_ENUM(TodoLoginPollKind, uint8_t, Pending, Allowed, Failed)

    struct TodoLoginPoll {
        TodoLoginPollKind kind = TodoLoginPollKind::Failed;
        /// The token of an `Allowed` answer, only there
        TodoSecret token;
        /// The person's name of an `Allowed` answer, never empty
        String name;
        /// A `Failed` answer's sentence: the store's `detail`, never an HTML page and never the token
        String text;
    };

    /// What may be done with the page's address a start answer names
    CORE_ENUM(TodoLoginPageTrust, uint8_t, Hidden, Shown, Open)

    /// `{"host":"..."}` for `login/start`
    [[nodiscard]] String MakeTodoLoginStartBody(StringView host);

    /// `{"secret":"..."}` for `login/poll`; the one place the secret is revealed
    [[nodiscard]] String MakeTodoLoginPollBody(const TodoSecret& secret);

    /**
     * @brief Reads the answer of `login/start` (a remote program's text: "The store's answers" of `src/Widgets/Todo/CLAUDE.md`).
     *
     * A missing or wrong-typed `code`, `url`, `secret` or `expiresIn`, a code or a secret that is empty, over its cap or not plain ASCII (a
     * cut code or secret is a wrong one) is an error sentence that never quotes the body. `expiresIn` and `interval` are clamped to their
     * ranges; a missing or non-numeric `interval` is the default.
     */
    [[nodiscard]] std::expected<TodoDeviceCode, String> ParseTodoLoginStart(StringView body);

    /**
     * @brief Reads one answer of `login/poll` by its HTTP @p status.
     *
     * 200 with `"status": "pending"` is Pending and 200 with a usable `token` is Allowed. **Any other 200 is Failed**, never Pending: a poll
     * must not go on to the end of the code's life over garbage. A non-200 is Failed with the store's `detail` or its status.
     */
    [[nodiscard]] TodoLoginPoll ParseTodoLoginPoll(int status, StringView body);

    /**
     * @brief What may be done with @p page, the address a start answer names, for the store at @p address (the output of CheckTodoAddress).
     *
     * The page is a remote program's text and opening it starts a browser: it is **shown** only as printable ASCII within
     * kMaxTodoSignInPageBytes, `https://`, or `http://` to this machine, with no user name; **opened** only when its scheme, host and port are
     * also the store's own. A page that is neither is not shown and not opened, and the flow goes on with the code.
     */
    [[nodiscard]] TodoLoginPageTrust ClassifyTodoLoginPage(StringView page, StringView address);

    /// Where the sign-in of the editor is: no flow, the start request is on its way, the code waits to be allowed, a poll is on its way, a
    /// token was taken in, the flow ended in an error, the person ended it
    CORE_ENUM(TodoSignInPhase, uint8_t, Idle, Starting, Waiting, Polling, Done, Failed, Cancelled)

    /**
     * @brief The device code flow of the editor's sign-in, as a state machine over seconds the caller passes in.
     *
     * No network, clock or file: `TodoSession` sends the requests and gives the answers, and writes the token of TakeLogin(). A late answer
     * (one for a phase the flow has left) is ignored. **The secret and the token live only in a TodoSecret** and only while the flow needs
     * them: the secret is dropped when the flow leaves Waiting and Polling, the token when TakeLogin() takes it or a new Begin() starts. No
     * sentence of GetText(), no getter and no Format shows either; a text of the store that holds the secret is replaced by a generic one.
     * Nothing here allocates in a getter, ShouldPoll() included.
     */
    class TodoSignInFlow {
    public:
        /// Starts a flow for the store at @p address (checked by CheckTodoAddress, an error sentence otherwise); refused while one runs. The
        /// caller sends MakeTodoLoginStartBody() to `login/start`.
        [[nodiscard]] std::expected<void, String> Begin(StringView address);

        /// The answer of `login/start` (only in Starting)
        void OnStarted(int status, StringView body, double now);

        /// A poll is due: Waiting, `NextPollAt()` reached and the code still alive
        [[nodiscard]] bool ShouldPoll(double now) const;

        /// The poll is on its way (Waiting to Polling)
        void OnPollSent();

        /// The answer of `login/poll` (only in Polling)
        void OnPolled(int status, StringView body, double now);

        /// A request that got no answer ends the flow, as `todo.py login` ends; the person presses Sign in again
        void OnTransportFailure(StringView text);

        /// The code's life is over (checked in Waiting; a poll on its way is answered first)
        void Expire(double now);

        /// The person ends a flow that runs; Done keeps its token for TakeLogin()
        void Cancel();

        /// The sign-in to store, once, after Done
        [[nodiscard]] Optional<TodoLogin> TakeLogin();

        /// The token of a Done flow could not be written (@p text is the writer's sentence, which never quotes it): the flow ends as Failed
        void OnSaveFailed(StringView text);

        /// The page was handed to the browser (or tried): ShouldOpenPage() is false from now
        void OnPageOpened();

        /// The body for the poll that is due: the secret of the code, empty when the flow is not Waiting or Polling
        [[nodiscard]] String MakePollBody() const;

        [[nodiscard]] TodoSignInPhase GetPhase() const {
            return _phase;
        }

        [[nodiscard]] bool IsRunning() const {
            return _phase == TodoSignInPhase::Starting || _phase == TodoSignInPhase::Waiting || _phase == TodoSignInPhase::Polling;
        }

        /// The store the flow talks to, as CheckTodoAddress wrote it; empty before Begin()
        [[nodiscard]] const String& GetAddress() const {
            return _address;
        }

        /// The code to show; empty unless Waiting or Polling
        [[nodiscard]] const String& GetCode() const {
            return _code;
        }

        /// The page's address to show; empty when none came or it was not trusted
        [[nodiscard]] const String& GetPage() const {
            return _page;
        }

        /// The page is the store's own and nobody has opened it yet
        [[nodiscard]] bool ShouldOpenPage() const {
            return _openPage;
        }

        /// One sentence for the state line
        [[nodiscard]] const String& GetText() const {
            return _text;
        }

        [[nodiscard]] double NextPollAt() const {
            return _nextPollAt;
        }

        /// Moves on every change of what the view shows
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

    private:
        void Enter(TodoSignInPhase phase, String text);
        void DropSecrets();
        void Fail(const String& text);
        /// @p text unless it holds the secret
        [[nodiscard]] String Safe(StringView text) const;

        TodoSignInPhase _phase = TodoSignInPhase::Idle;
        String _address;
        String _code;
        String _page;
        String _text;
        TodoSecret _secret;
        TodoLogin _login;
        double _expiresAt = 0;
        double _interval = kTodoSignInDefaultIntervalSeconds;
        double _nextPollAt = 0;
        uint32_t _version = 0;
        bool _openPage = false;
    };

    template <>
    struct Formatter<TodoDeviceCode> : TextFormatter {
        FormatContext::iterator Format(const TodoDeviceCode& code, FormatContext& ctx) const {
            return FormatText(BECore::Format("TodoDeviceCode{{code={}, page={}, secret={}}}", code.code, code.page, code.secret), ctx);
        }
    };

    template <>
    struct Formatter<TodoSignInFlow> : TextFormatter {
        FormatContext::iterator Format(const TodoSignInFlow& flow, FormatContext& ctx) const {
            return FormatText(BECore::Format("TodoSignInFlow{{phase={}, address={}, secret=<token>}}", EnumUtils<TodoSignInPhase>::ToString(flow.GetPhase()), flow.GetAddress()), ctx);
        }
    };

}  // namespace BECore

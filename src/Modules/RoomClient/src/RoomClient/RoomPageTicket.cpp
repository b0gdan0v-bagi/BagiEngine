#include "RoomPageTicket.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Rooms/RoomLimits.h>

#if PLATFORM_WEB
#include <emscripten/em_asm.h>
#include <emscripten/threading.h>
#endif

namespace BECore {

    namespace {

        constexpr StringView kTicketMember = "ticket";

#if PLATFORM_WEB
        constexpr int kPagePending = -1;

        // The requests live in the page, whose script runs on its main thread (a Worker has no window and no session of the visitor)
        void CheckOwner() {
            ASSERT(emscripten_is_main_browser_thread(), "RoomPageTicket is used off the main thread");
        }

        // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it (it splits === into == =). A comma outside
        // parentheses would end the macro's first argument, hence the parenthesized objects
        // clang-format off

        // Starts the request and returns its number, 0 where there is no page to ask. The answer waits in Module for PollInPage
        int StartInPage(int limitMs) {
            return EM_ASM_INT({
                if (typeof window === 'undefined' || typeof fetch !== 'function') {
                    return 0;
                }
                var requests = Module.bagiTicketRequests || (Module.bagiTicketRequests = ({ next: 1, open: new Map() }));
                var id = requests.next++;
                var request = ({ abort: new AbortController(), done: false, bytes: null });
                requests.open.set(id, request);
                var timer = setTimeout(function () { request.abort.abort(); }, $0);
                var finish = function (bytes) {
                    clearTimeout(timer);
                    request.done = true;
                    request.bytes = bytes;
                };
                fetch('/ticket', ({ credentials: 'same-origin', cache: 'no-store', signal: request.abort.signal }))
                    .then(function (response) { return response.status === 200 ? response.arrayBuffer() : null; })
                    .then(function (buffer) { finish(buffer ? new Uint8Array(buffer) : null); }, function () { finish(null); });
                return id;
            }, limitMs);
        }

        // kPagePending while the request is under way; else forgets it and returns the size of the answer written to `to`, 0 for none (another
        // status than 200, a network failure, the time limit, an answer over `capacity`)
        int PollInPage(int id, char* to, int capacity) {
            return EM_ASM_INT({
                var requests = Module.bagiTicketRequests;
                var request = requests && requests.open.get($0);
                if (!request) {
                    return 0;
                }
                if (!request.done) {
                    return -1;
                }
                requests.open.delete($0);
                if (!request.bytes || request.bytes.length > $2) {
                    return 0;
                }
                HEAPU8.set(request.bytes, $1);
                return request.bytes.length;
            }, id, to, capacity);
        }

        void CancelInPage(int id) {
            EM_ASM({
                var requests = Module.bagiTicketRequests;
                var request = requests && requests.open.get($0);
                if (request) {
                    requests.open.delete($0);
                    request.abort.abort();
                }
            }, id);
        }
        // clang-format on
#endif

    }  // namespace

    Optional<String> ReadPageTicketAnswer(StringView answer) {
        // The JSON lexer would ignore what follows a NUL byte
        if (answer.size() > kMaxPageTicketAnswerBytes || answer.find('\0') != StringView::npos) {
            return std::nullopt;
        }
        JsonTape tape;
        if (!tape.Parse(answer)) {
            return std::nullopt;
        }
        Optional<String> ticket = GetParamString(JsonView(tape, 0), kTicketMember);
        if (!ticket || ticket->empty() || ticket->size() > RoomLimits::kMaxTicketBytes) {
            return std::nullopt;
        }
        return ticket;
    }

    RoomPageTicket::~RoomPageTicket() {
#if PLATFORM_WEB
        if (_requestId != 0) {
            CancelInPage(_requestId);
        }
#endif
    }

    void RoomPageTicket::Request() {
        if (_status == RoomPageTicketStatus::Pending) {
            return;
        }
        _ticket.clear();
        _status = RoomPageTicketStatus::None;
#if PLATFORM_WEB
        CheckOwner();
        _requestId = StartInPage(static_cast<int>(kPageTicketTimeLimit.count()));
        if (_requestId != 0) {
            _status = RoomPageTicketStatus::Pending;
        }
#endif
        // The outcome is the next Poll()'s to tell, and a loop that runs on demand may have none coming
        if (CoreManager::IsInstanceCreated()) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    RoomPageTicketStatus RoomPageTicket::Poll() {
#if PLATFORM_WEB
        if (_status != RoomPageTicketStatus::Pending) {
            return _status;
        }
        CheckOwner();
        Array<char, kMaxPageTicketAnswerBytes> answer;
        const int size = PollInPage(_requestId, answer.data(), static_cast<int>(answer.size()));
        if (size == kPagePending) {
            // The page announces no answer: the caller has to ask again, in the next frame
            if (CoreManager::IsInstanceCreated()) {
                CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
            }
            return _status;
        }
        _requestId = 0;
        _status = RoomPageTicketStatus::None;
        if (auto ticket = ReadPageTicketAnswer(StringView(answer.data(), static_cast<size_t>(size)))) {
            _ticket = std::move(*ticket);
            _status = RoomPageTicketStatus::Ready;
        }
#endif
        return _status;
    }

}  // namespace BECore

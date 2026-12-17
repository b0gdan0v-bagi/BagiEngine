#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzHttpResponseInput.h>
#include <Fuzz/FuzzTargets.h>
#include <RemoteControl/HttpClientMessage.h>

namespace BECore::Fuzz {

    namespace {

        constexpr size_t kMaxPieceSize = 31;

        struct Outcome {
            HttpResponseState state = HttpResponseState::NeedMore;
            HttpResponseFault fault = HttpResponseFault::None;
            HttpClientResponse response;
            String error;
        };

        /// What the reader makes of @p bytes fed in pieces of @p piece bytes (0: in one), then the end of the stream
        Outcome Run(Span<const uint8_t> bytes, size_t limit, size_t piece) {
            HttpResponseReader reader(limit);
            if (piece == 0) {
                reader.Feed(bytes);
            } else {
                for (size_t at = 0; at < bytes.size(); at += piece) {
                    reader.Feed(bytes.subspan(at, std::min(piece, bytes.size() - at)));
                }
            }
            const HttpResponseState before = reader.GetState();
            const HttpResponseState after = reader.Finish();
            // A final state stays what it was; the end of the stream settles every other
            FUZZ_CHECK(after != HttpResponseState::NeedMore);
            FUZZ_CHECK(before == HttpResponseState::NeedMore || before == after);
            // What comes after the end changes nothing
            FUZZ_CHECK(reader.Feed(bytes) == after);

            Outcome outcome;
            outcome.state = after;
            outcome.fault = reader.GetFault();
            outcome.error = reader.GetError();
            if (after == HttpResponseState::Done) {
                outcome.response = reader.TakeResponse();
            }
            return outcome;
        }

        bool HasLineBreakOrNul(StringView text) {
            return text.find_first_of(StringView("\r\n\0", 3)) != StringView::npos;
        }

        void CheckOutcome(const Outcome& outcome, size_t limit) {
            if (outcome.state == HttpResponseState::Failed) {
                FUZZ_CHECK(outcome.fault != HttpResponseFault::None);
                FUZZ_CHECK(IsTidyMessage(outcome.error));
                FUZZ_CHECK(outcome.response.body.empty());
                return;
            }
            const HttpClientResponse& response = outcome.response;
            FUZZ_CHECK(outcome.fault == HttpResponseFault::None);
            FUZZ_CHECK(response.status >= 200 && response.status <= 599);
            // A redirect is never an answer, and the two statuses without a body have none
            FUZZ_CHECK(response.status < 300 || response.status >= 400 || response.status == 304);
            FUZZ_CHECK(response.body.size() <= limit);
            FUZZ_CHECK((response.status != 204 && response.status != 304) || response.body.empty());
            FUZZ_CHECK(!HasLineBreakOrNul(response.etag) && !HasLineBreakOrNul(response.contentType));
        }

        void CheckSame(const Outcome& reference, const Outcome& other) {
            FUZZ_CHECK(reference.state == other.state);
            FUZZ_CHECK(reference.fault == other.fault);
            FUZZ_CHECK(reference.error == other.error);
            FUZZ_CHECK(reference.response.status == other.response.status);
            FUZZ_CHECK(reference.response.etag == other.response.etag);
            FUZZ_CHECK(reference.response.contentType == other.response.contentType);
            FUZZ_CHECK(reference.response.body == other.response.body);
        }

    }  // namespace

    void FuzzHttpResponse(const uint8_t* data, size_t size) {
        using namespace HttpResponseInput;
        if (size < 2) {
            return;
        }
        const size_t limit = kBodyLimits[data[0] % kBodyLimitCount];
        const size_t piece = data[1] % kMaxPieceSize + 1;
        const Span<const uint8_t> stream(data + 2, size - 2);

        const Outcome whole = Run(stream, limit, 0);
        CheckOutcome(whole, limit);
        // The same bytes cut anywhere are the same answer
        CheckSame(whole, Run(stream, limit, 1));
        CheckSame(whole, Run(stream, limit, piece));
    }

}  // namespace BECore::Fuzz

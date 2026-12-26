#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuTransport.h>

namespace BECore::Tests {

    /// The only token the fake server accepts
    inline constexpr StringView kArtGenGpuTestToken = "gpu-test-token-4711";

    /**
     * The server of "My GPU machine" as scripted answers with no network, given to the code under test as its transport. A request is
     * answered by the script of its method and path; an unscripted one is a 404, a wrong token a 401, as the contract has them.
     */
    class FakeArtGenGpuServer final : public IArtGenGpuTransport {
    public:
        struct Seen {
            ArtGenGpuMethod method = ArtGenGpuMethod::Get;
            ArtGenGpuContent content = ArtGenGpuContent::Json;
            String address;
            String path;
            String body;
        };

        /// What every request of @p method and @p path is answered from now on
        void Answer(ArtGenGpuMethod method, StringView path, int status, String body) {
            _scripts[Key(method, path)] = {status, std::move(body)};
        }

        /// The next request of @p method and @p path only, before what Answer() set; several are used in order
        void AnswerOnce(ArtGenGpuMethod method, StringView path, int status, String body) {
            _once[Key(method, path)].push_back({status, std::move(body)});
        }

        void SetOffline(bool offline) {
            _offline = offline;
        }

        /// Holds the answers back until Deliver() (a request in flight)
        void Hold(bool held) {
            _held = held;
        }

        void Deliver() {
            for (const ArtGenGpuRequest& request : _heldRequests) {
                _replies.push_back(Reply(request));
            }
            _heldRequests.clear();
        }

        [[nodiscard]] const Vector<Seen>& GetSeen() const {
            return _seen;
        }

        [[nodiscard]] int GetCancels() const {
            return _cancels;
        }

        void Start(ArtGenGpuRequest request) override {
            _seen.push_back({request.method, request.content, request.address, request.path, request.body});
            if (_held) {
                _heldRequests.push_back(std::move(request));
                return;
            }
            _replies.push_back(Reply(request));
        }

        Optional<ArtGenGpuReply> TakeReply() override {
            if (_replies.empty()) {
                return std::nullopt;
            }
            ArtGenGpuReply reply = std::move(_replies.front());
            _replies.erase(_replies.begin());
            return reply;
        }

        void Cancel() override {
            ++_cancels;
            _heldRequests.clear();
        }

    private:
        struct Scripted {
            int status = 200;
            String body;
        };

        static String Key(ArtGenGpuMethod method, StringView path) {
            return Format("{} {}", method == ArtGenGpuMethod::Post ? "POST" : "GET", path);
        }

        ArtGenGpuReply Reply(const ArtGenGpuRequest& request) {
            ArtGenGpuReply reply;
            reply.tag = request.tag;
            if (_offline) {
                reply.failure = ArtGenGpuFailure::Offline;
                reply.text = "no connection to the server";
                return reply;
            }
            Scripted answer{404, R"({"detail": "Not Found"})"};
            const String key = Key(request.method, request.path);
            if (request.token.Reveal() != kArtGenGpuTestToken) {
                answer = {401, R"({"detail": "the token is not one of ours"})"};
            } else if (const auto once = _once.find(key); once != _once.end() && !once->second.empty()) {
                answer = std::move(once->second.front());
                once->second.erase(once->second.begin());
            } else if (const auto script = _scripts.find(key); script != _scripts.end()) {
                answer = script->second;
            }
            reply.status = answer.status;
            reply.body = std::move(answer.body);
            return reply;
        }

        HashMap<String, Scripted> _scripts;
        HashMap<String, Vector<Scripted>> _once;
        Vector<Seen> _seen;
        Vector<ArtGenGpuRequest> _heldRequests;
        Vector<ArtGenGpuReply> _replies;
        int _cancels = 0;
        bool _offline = false;
        bool _held = false;
    };

}  // namespace BECore::Tests

#include "ArtGenGpuTransport.h"

#include <BECore/Time/FrameWake.h>

#if BE_WITH_REMOTE_CONTROL
#include <BECore/Utils/RequestWorker.h>
#include <RemoteControl/HttpClient.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#endif

namespace BECore {

#if BE_WITH_REMOTE_CONTROL

    namespace {

        constexpr const char* kThreadName = "ArtGen GPU";
        constexpr uint32_t kThreadOrder = 241;  // beside the Todo store's thread in a trace
        /// A file may be a model on a slow link
        constexpr std::chrono::milliseconds kFileTimeout = std::chrono::minutes(10);

        constexpr StringView kAccept = "Accept";
        constexpr StringView kContentType = "Content-Type";
        constexpr StringView kJson = "application/json";

        ArtGenGpuFailure ToFailure(HttpClientErrorKind kind) {
            switch (kind) {
                case HttpClientErrorKind::Connect:
                case HttpClientErrorKind::Tls:
                case HttpClientErrorKind::Timeout:
                    return ArtGenGpuFailure::Offline;
                case HttpClientErrorKind::Cancelled:
                    return ArtGenGpuFailure::Cancelled;
                case HttpClientErrorKind::Url:
                case HttpClientErrorKind::Protocol:
                case HttpClientErrorKind::TooLarge:
                    break;
            }
            return ArtGenGpuFailure::Protocol;
        }

        ArtGenGpuReply Ask(const ArtGenGpuRequest& request, const std::atomic<bool>& cancel) {
            ArtGenGpuReply reply;
            reply.tag = request.tag;

            const auto url = ParseHttpUrl(Format("{}{}", request.address, request.path));
            if (!url) {
                reply.failure = ArtGenGpuFailure::Protocol;
                reply.text = Format("the address of the server is not usable: {}", url.error());
                return reply;
            }
            HttpClientRequest http;
            http.method = request.method == ArtGenGpuMethod::Post ? "POST" : "GET";
            http.bearerToken = request.token.Reveal();
            if (request.method == ArtGenGpuMethod::Post) {
                http.headers.push_back({String(kContentType), String(kJson)});
                http.body = request.body;
            }
            HttpClientSettings settings;
            if (request.content == ArtGenGpuContent::File) {
                settings.maxBodyBytes = static_cast<size_t>(kMaxArtGenGpuFileBytes);
                settings.totalTimeout = kFileTimeout;
            } else {
                http.headers.push_back({String(kAccept), String(kJson)});
            }

            auto answer = HttpClient::Send(*url, std::move(http), settings, &cancel);
            if (!answer) {
                reply.failure = ToFailure(answer.error().kind);
                reply.text = std::move(answer.error().text);
                return reply;
            }
            reply.status = answer->status;
            reply.body = std::move(answer->body);
            return reply;
        }

        /// HttpClient::Send() on a RequestWorker, whose rules of a second Start() and of the reply apply. The destructor returns within
        /// Socket::kWakeInterval of a request in flight; a name lookup and a blocked write are the waits it cannot end
        class HttpArtGenGpuTransport final : public IArtGenGpuTransport {
        public:
            HttpArtGenGpuTransport() : _worker(BE_LOCK_SITE("ArtGen GPU transport"), kThreadName, kThreadOrder, &Ask, &WakeMainLoop) {}

            void Start(ArtGenGpuRequest request) override {
                _worker.Start(std::move(request));
            }

            Optional<ArtGenGpuReply> TakeReply() override {
                return _worker.TakeReply();
            }

            void Cancel() override {
                _worker.Cancel();
            }

        private:
            RequestWorker<ArtGenGpuRequest, ArtGenGpuReply> _worker;
        };

    }  // namespace

    UniquePtr<IArtGenGpuTransport> MakeArtGenGpuTransport() {
        return MakeUnique<HttpArtGenGpuTransport>();
    }

#else

    namespace {

        class OfflineArtGenGpuTransport final : public IArtGenGpuTransport {
        public:
            void Start(ArtGenGpuRequest request) override {
                ArtGenGpuReply reply;
                reply.tag = request.tag;
                reply.failure = ArtGenGpuFailure::Offline;
                reply.text = "this build has no network";
                _reply = std::move(reply);
                WakeMainLoop();
            }

            Optional<ArtGenGpuReply> TakeReply() override {
                Optional<ArtGenGpuReply> reply = std::move(_reply);
                _reply.reset();
                return reply;
            }

            void Cancel() override {
                _reply.reset();
            }

        private:
            Optional<ArtGenGpuReply> _reply;
        };

    }  // namespace

    UniquePtr<IArtGenGpuTransport> MakeArtGenGpuTransport() {
        return MakeUnique<OfflineArtGenGpuTransport>();
    }

#endif  // BE_WITH_REMOTE_CONTROL

}  // namespace BECore

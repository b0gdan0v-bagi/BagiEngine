#include "SDLWebPost.h"

#ifdef __EMSCRIPTEN__
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <emscripten/em_asm.h>
#include <emscripten/threading.h>
#endif

namespace BECore {

    namespace {

        constexpr unsigned char kFirstPrintable = 0x21;
        constexpr unsigned char kLastPrintable = 0x7e;

    }  // namespace

    bool IsWebPostPathValid(StringView path) {
        if (path.empty() || path.size() > kWebPostMaxPathBytes) {
            return false;
        }
        if (path[0] != '/' || (path.size() > 1 && path[1] == '/') || path.find("..") != StringView::npos) {
            return false;
        }
        for (const char c : path) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < kFirstPrintable || byte > kLastPrintable || c == '\\') {
                return false;
            }
        }
        return true;
    }

#ifdef __EMSCRIPTEN__
    namespace {

        // The page's script and its answers live on the main thread (a Worker has no window)
        void CheckOwner() {
            ASSERT(emscripten_is_main_browser_thread(), "WebPost is used off the main thread");
        }

        // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it (it splits === into == =)
        // clang-format off
        bool PageHasWebPost() {
            return EM_ASM_INT({
                if (typeof window === 'undefined') {
                    return 0;
                }
                var post = window.bagiWebPost;
                return post && typeof post.start === 'function' && typeof post.poll === 'function' ? 1 : 0;
            }) != 0;
        }

        // The texts reach the page as UTF-8 bytes of the wasm memory. The copy by slice() is needed: in a threaded build the memory
        // is shared, and neither a TextDecoder nor fetch() takes a view of a shared buffer. Returns the id of the page's script, 0 when it refused.
        int PostFromPage(const char* path, int pathSize, const uint8_t* body, int bodySize, bool bodyIsText, const char* contentType, int contentTypeSize) {
            return EM_ASM_INT({
                var decoder = new TextDecoder();
                var read = function (pointer, size) {
                    return decoder.decode(HEAPU8.slice(pointer, pointer + size));
                };
                var body = HEAPU8.slice($2, $2 + $3);
                return window.bagiWebPost.start(read($0, $1), $4 ? decoder.decode(body) : body, read($5, $6));
            }, path, pathSize, body, bodySize, bodyIsText ? 1 : 0, contentType, contentTypeSize);
        }

        int PollPage(WebPostId id) {
            return EM_ASM_INT({
                var post = typeof window === 'undefined' ? null : window.bagiWebPost;
                return post ? post.poll($0) : 0;
            }, static_cast<int>(id));
        }
        // clang-format on

        constexpr int kPagePending = -1;

    }  // namespace

    bool WebPostIsAvailable() {
        CheckOwner();
        return PageHasWebPost();
    }
#else
    bool WebPostIsAvailable() {
        return false;
    }
#endif

    namespace {

        std::expected<WebPostId, String> StartPost(StringView path, Span<const uint8_t> body, [[maybe_unused]] bool bodyIsText, StringView contentType) {
            if (!IsWebPostPathValid(path)) {
                return std::unexpected(String("bad path"));
            }
            if (body.size() > kWebPostMaxBodyBytes) {
                return std::unexpected(String("body too large"));
            }
            if (contentType.size() > kWebPostMaxContentTypeBytes) {
                return std::unexpected(String("bad content type"));
            }
#ifdef __EMSCRIPTEN__
            if (!WebPostIsAvailable()) {
                static bool logged = false;
                if (!logged) {
                    logged = true;
                    LOG_WARNING("[SDLWebPost] the page has no window.bagiWebPost (a custom shell?): nothing can be posted");
                }
                return std::unexpected(String("unavailable"));
            }
            // The sizes are bounded above, so they fit an int
            const int id = PostFromPage(path.data(), static_cast<int>(path.size()), body.data(), static_cast<int>(body.size()), bodyIsText, contentType.data(), static_cast<int>(contentType.size()));
            if (id <= 0) {
                return std::unexpected(String("refused"));
            }
            return static_cast<WebPostId>(id);
#else
            return std::unexpected(String("unavailable"));
#endif
        }

    }  // namespace

    std::expected<WebPostId, String> WebPostStart(StringView path, StringView body, StringView contentType) {
        return StartPost(path, {reinterpret_cast<const uint8_t*>(body.data()), body.size()}, true, contentType);
    }

    std::expected<WebPostId, String> WebPostStartBytes(StringView path, Span<const uint8_t> body, StringView contentType) {
        return StartPost(path, body, false, contentType);
    }

    WebPostResult WebPostPoll([[maybe_unused]] WebPostId id) {
#ifdef __EMSCRIPTEN__
        if (id == 0) {
            return {WebPostStatus::Failed, 0};
        }
        CheckOwner();
        const int answer = PollPage(id);
        if (answer == kPagePending) {
            // The page's script answers no one: the caller has to ask again, in the next frame
            CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
            return {WebPostStatus::Pending, 0};
        }
        if (answer <= 0) {
            return {WebPostStatus::Failed, 0};
        }
        return {WebPostStatus::Done, answer};
#else
        return {WebPostStatus::Failed, 0};
#endif
    }

}  // namespace BECore

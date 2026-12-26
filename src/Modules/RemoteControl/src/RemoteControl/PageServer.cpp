#include "PageServer.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <RemoteControl/WebSocketListener.h>

namespace BECore {

    namespace {

        /// A browser opens several connections to one host and keeps spare ones silent, and there may be several tabs
        constexpr size_t kMaxPageConnections = 32;
        /// The pack of a project is one file of the size of its content, and the deadline is for the whole answer
        constexpr std::chrono::minutes kPageSendTimeout{10};
        /// Stop() runs on the main thread, and a download that is cut is asked for again by the next load
        constexpr std::chrono::milliseconds kPageStopGrace{100};

        constexpr StringView kIndexPage = "index.html";
        constexpr size_t kEscapeLength = 3;  // `%` and two hex digits

        struct ContentType {
            StringView extension;
            StringView type;
        };

        /// The types of tools/web/serve.py, so a page behaves here as on the host that serves it with that script
        constexpr Array<ContentType, 16> kContentTypes = {{{".html", "text/html; charset=utf-8"},
                                                           {".js", "text/javascript"},
                                                           {".mjs", "text/javascript"},
                                                           {".wasm", "application/wasm"},
                                                           {".data", "application/octet-stream"},
                                                           {".json", "application/json"},
                                                           {".webmanifest", "application/manifest+json"},
                                                           {".css", "text/css; charset=utf-8"},
                                                           {".txt", "text/plain; charset=utf-8"},
                                                           {".png", "image/png"},
                                                           {".jpg", "image/jpeg"},
                                                           {".jpeg", "image/jpeg"},
                                                           {".webp", "image/webp"},
                                                           {".svg", "image/svg+xml"},
                                                           {".ico", "image/x-icon"},
                                                           {".map", "application/json"}}};
        constexpr StringView kDefaultContentType = "application/octet-stream";

        StringView ContentTypeOf(StringView path) {
            const StringView extension = PathExtension(path);
            for (const ContentType& entry : kContentTypes) {
                if (AsciiText::EqualsIgnoreCase(entry.extension, extension)) {
                    return entry.type;
                }
            }
            return kDefaultContentType;
        }

        /// One segment of a target, decoded; nullopt for one that is refused
        Optional<String> DecodeSegment(StringView segment) {
            String name;
            name.reserve(segment.size());
            for (size_t i = 0; i < segment.size(); ++i) {
                if (segment[i] != '%') {
                    name.push_back(segment[i]);
                    continue;
                }
                if (segment.size() - i < kEscapeLength) {
                    return std::nullopt;
                }
                uint8_t byte = 0;
                const char* const end = segment.data() + i + kEscapeLength;
                const auto [last, error] = std::from_chars(segment.data() + i + 1, end, byte, 16);
                if (error != std::errc{} || last != end) {
                    return std::nullopt;
                }
                name.push_back(static_cast<char>(byte));
                i += kEscapeLength - 1;
            }
            const bool separates = std::any_of(name.begin(), name.end(), [](char letter) { return letter == '/' || letter == '\\' || letter == '\0'; });
            if (name.empty() || name == "." || name == ".." || separates) {
                return std::nullopt;
            }
            return name;
        }

        HttpResponse NotFound() {
            return MakeErrorResponse({HttpStatus::kNotFound, "there is nothing at this path"});
        }

        HttpServerSettings PageServerSettings() {
            HttpServerSettings settings;
            settings.maxConnections = kMaxPageConnections;
            settings.sendTimeout = kPageSendTimeout;
            settings.stopGrace = kPageStopGrace;
            settings.logName = "Page server";
            settings.threadName = "Page";
            return settings;
        }

    }  // namespace

    Optional<String> PagePathOfTarget(StringView target) {
        if (!target.starts_with('/')) {
            return std::nullopt;
        }
        target = target.substr(0, target.find('?'));
        target.remove_prefix(1);
        if (target.empty()) {
            return String(kIndexPage.data(), kIndexPage.size());
        }
        String path;
        for (;;) {
            const size_t end = target.find('/');
            const Optional<String> name = DecodeSegment(target.substr(0, end));
            if (!name) {
                return std::nullopt;
            }
            path.append(*name);
            if (end == StringView::npos) {
                return path;
            }
            path.push_back('/');
            target.remove_prefix(end + 1);
        }
    }

    PageServer::PageServer()
        : _server(PageServerSettings(), HttpLocalPolicy{.kind = HttpPolicyKind::Pages}, HttpServerHandler{.answer = [this](const HttpRequest& request) { return Answer(request); }, .wake = {}}) {}

    std::expected<uint16_t, ControlError> PageServer::Start(StringView folder, uint16_t port) {
        if (IsRunning()) {
            return std::unexpected(MakeControlError(RemoteControlErrors::kAlreadyRunning, "the server is already running"));
        }
        auto root = CanonicalPath(folder);
        if (!root || !IsDirectory(*root)) {
            return std::unexpected(MakeControlError(RemoteControlErrors::kNoFolder, Format("there is no folder at {}", folder)));
        }
        _root = std::move(*root);
        return _server.Start(port);
    }

    HttpResponse PageServer::Answer(const HttpRequest& request) const {
        const Optional<String> relative = PagePathOfTarget(request.target);
        if (!relative) {
            return NotFound();
        }
        // The canonical form follows every link, so a file that is not under the folder's is one a link led out to
        const auto path = CanonicalPath(Format("{}/{}", _root, *relative));
        if (!path || !PathIsUnder(*path, _root)) {
            return NotFound();
        }
        const Optional<FileInfo> info = GetFileInfo(*path);
        if (!info || info->kind != FileKind::File) {
            return NotFound();
        }
        auto file = File::Open(*path, FileMode::Read);
        if (!file) {
            LOG_WARNING("Page server: {}", file.error());
            return NotFound();
        }
        const auto size = file->Size();
        if (!size) {
            LOG_WARNING("Page server: the size of {} is unknown: {}", *path, size.error());
            return MakeErrorResponse({HttpStatus::kInternalError, "the file cannot be read"});
        }

        HttpResponse response;
        const StringView type = ContentTypeOf(*relative);
        response.headers.push_back({"Content-Type", String(type.data(), type.size())});
        // The names are the same in every export, so nothing is reused without asking again
        response.headers.push_back({"Cache-Control", "no-cache"});
        response.file = HttpFileBody{std::move(*file), *size};
        return response;
    }

}  // namespace BECore

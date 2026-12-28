#include "ReleaseCheck.h"

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/VersionText.h>
#include <Generated/ReleaseCheck.gen.hpp>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>
#include <Widgets/EditorLayout/AppUpdate/CurlRequest.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr auto kReleaseConfigName = "ReleaseConfig"_intern;
        constexpr StringView kSecureScheme = "https://";
        constexpr StringView kFileScheme = "file://";
        constexpr StringView kVersionKey = "version";
        constexpr StringView kUrlKey = "url";
        constexpr StringView kBuildKey = "build";

        constexpr uint32_t kCurlMaxSeconds = 10;
        /// Short: quitting the editor waits for a request still under way
        constexpr uint32_t kCurlKillGraceMs = 500;

        /// Whether @p link may be shown and opened: `https://` and a text with nothing that could break a line
        bool IsReleaseLink(StringView link) {
            return link.size() > kSecureScheme.size() && link.starts_with(kSecureScheme) && std::all_of(link.begin(), link.end(), [](char symbol) { return symbol > ' ' && symbol <= '~'; });
        }

        void LogNoCheck(StringView reason) {
            LOG_WARNING("Editor: no check for a newer release: {}", reason);
        }

        class DesktopReleaseServices final : public IReleaseServices {
        public:
            std::expected<void, String> Ask(StringView address) override {
                ChildProcessOptions options;
                // `-q` must come first: a person's `.curlrc` would change what the program prints
                options.arguments = {String(kCurlProgram),
                                     "-q",
                                     "--silent",
                                     "--show-error",
                                     "--fail",
                                     "--location",
                                     "--globoff",
                                     "--max-time",
                                     Format("{}", kCurlMaxSeconds),
                                     "--max-filesize",
                                     Format("{}", kMaxReleaseAnswerBytes),
                                     "--proto",
                                     "=https,file",
                                     "--proto-redir",
                                     "=https",
                                     "--url",
                                     String(address.data(), address.size())};
                options.maxLineBytes = kMaxReleaseAnswerBytes;
                options.killGraceMs = kCurlKillGraceMs;
                options.onActivity = [] { WakeMainLoop(); };
                auto process = ChildProcess::Start(std::move(options));
                if (!process) {
                    return std::unexpected(std::move(process.error()));
                }
                _process = std::move(*process);
                return {};
            }

            Optional<std::expected<String, String>> TakeAnswer() override {
                if (!_process) {
                    return std::nullopt;
                }
                const Optional<int> exitCode = _process->Poll(_lines);
                for (const String& line : _lines) {
                    // `--max-filesize` stops only a transfer whose size the server tells, on an older curl
                    _tooLong = _tooLong || _text.size() + line.size() > kMaxReleaseAnswerBytes;
                    if (!_tooLong) {
                        _text.append(line);
                        _text.push_back('\n');
                    }
                }
                if (!exitCode) {
                    return std::nullopt;
                }
                std::expected<String, String> answer = std::move(_text);
                if (*exitCode != 0) {
                    String errors = _process->GetErrorTail();
                    std::replace(errors.begin(), errors.end(), '\n', ' ');
                    answer = std::unexpected(Format("curl ended with {}: {}", *exitCode, AsciiText::TrimWhitespace(errors)));
                } else if (_tooLong) {
                    answer = std::unexpected(Format("the answer is over {} bytes", kMaxReleaseAnswerBytes));
                }
                _process.reset();
                return answer;
            }

            void OpenLink(const String& url) override {
                if (!SDL_OpenURL(url.c_str())) {
                    LOG_WARNING("Editor: cannot open '{}': {}", url, SDL_GetError());
                }
            }

        private:
            UniquePtr<ChildProcess> _process;
            Vector<String> _lines;
            String _text;
            bool _tooLong = false;
        };

    }  // namespace

    std::expected<Optional<ReleaseOffer>, String> ParseReleaseAnswer(StringView text, uint64_t ownBuild) {
        if (text.size() > kMaxReleaseAnswerBytes) {
            return std::unexpected(Format("the answer is over {} bytes", kMaxReleaseAnswerBytes));
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(text); !parsed) {
            return std::unexpected(Format("the answer is not JSON: {}", parsed.error().message));
        }
        const JsonView root(tape, 0);
        const Optional<JsonView> version = root.Find(kVersionKey);
        const Optional<JsonView> url = root.Find(kUrlKey);
        ReleaseOffer offer;
        if (!version || !version->ReadText(offer.version) || !url || !url->ReadText(offer.url)) {
            return std::unexpected(String("the answer is not an object with the texts 'version' and 'url'"));
        }
        const Optional<VersionNumbers> numbers = ParseVersion(offer.version);
        if (!numbers) {
            return std::unexpected(String("'version' of the answer is not MAJOR.MINOR.PATCH"));
        }
        if (!IsReleaseLink(offer.url)) {
            return std::unexpected(String("'url' of the answer is not an https:// link"));
        }
        if (const Optional<JsonView> build = root.Find(kBuildKey)) {
            offer.build = build->AsUint64().value_or(0);
            if (offer.build == 0) {
                return std::unexpected(String("'build' of the answer is not a whole number above 0"));
            }
        }
        const bool newer = ownBuild != 0 && offer.build != 0 ? offer.build > ownBuild : IsNewerThanEngine(*numbers);
        if (!newer) {
            return Optional<ReleaseOffer>();
        }
        return Optional<ReleaseOffer>(std::move(offer));
    }

    Optional<ReleaseSettings> ReadReleaseSettings(const ConfigManager& configs) {
        const PoolString name = kReleaseConfigName;
        UniquePtr<IDeserializer> deserializer;
        // By the open project and not by the file that won: a project's file that does not load would switch the check off
        if (!configs.GetFileSystem().GetProjectFolder().Empty()) {
            if (IsProjectConfig(configs, name)) {
                LOG_WARNING("Editor: the project's {} is ignored: a project does not choose where a newer release is asked for", name.ToStringView());
            }
            deserializer = OpenProgramConfig(configs, name);
        } else {
            deserializer = configs.CreateDeserializer(name);
        }
        if (!deserializer) {
            return std::nullopt;
        }
        ReleaseSettings settings;
        settings.Deserialize(*deserializer);
        deserializer->FinishLoad();
        LogDeserializeErrors(name.ToStringView(), *deserializer);
        return settings;
    }

    UniquePtr<IReleaseServices> MakeDesktopReleaseServices() {
        return MakeUnique<DesktopReleaseServices>();
    }

    void ReleaseCheck::Start(const Optional<ReleaseSettings>& settings) {
        if (_started) {
            return;
        }
        _started = true;
        if (!settings) {
            return;
        }
        _ownBuild = settings->build;
        const StringView address = settings->url;
        if (!address.starts_with(kSecureScheme) && !address.starts_with(kFileScheme)) {
            LogNoCheck("the url of ReleaseConfig.xml is neither https:// nor file://");
            return;
        }
        _address = String(address.data(), address.size());
        if (!_services) {
            _services = MakeDesktopReleaseServices();
        }
        if (const auto asked = _services->Ask(address); !asked) {
            LogNoCheck(asked.error());
            return;
        }
        _waiting = true;
    }

    void ReleaseCheck::Update() {
        if (!_waiting) {
            return;
        }
        const Optional<std::expected<String, String>> answer = _services->TakeAnswer();
        if (!answer) {
            return;
        }
        _waiting = false;
        if (!answer->has_value()) {
            LogNoCheck(answer->error());
            return;
        }
        auto offer = ParseReleaseAnswer(**answer, _ownBuild);
        if (!offer) {
            LogNoCheck(offer.error());
            return;
        }
        _offer = std::move(*offer);
        if (_offer) {
            const String text = _offer->build != 0 ? Format("Version {} (build {}) is available: {}", _offer->version, _offer->build, _offer->url)
                                                   : Format("Version {} is available: {}", _offer->version, _offer->url);
            LOG_INFO("Editor: {}", text);
            EditorToastEvent::Emit(ToastLevel::Info, text);
        }
    }

    void ReleaseCheck::OpenOffer() {
        if (_offer) {
            _services->OpenLink(_offer->url);
        }
    }

}  // namespace BECore

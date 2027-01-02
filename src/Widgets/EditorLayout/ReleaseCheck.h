#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class ConfigManager;

    /// `ReleaseConfig.xml`, which only a package made for releases holds (EditorLayout/AppUpdate/CLAUDE.md, "The check for a newer release")
    struct ReleaseSettings {
        BE_CLASS(ReleaseSettings)

        /// Where the newest release is asked for, `https://` or `file://`
        BE_REFLECT_FIELD String url;
        /// The build of this package; 0 when unknown
        BE_REFLECT_FIELD uint64_t build = 0;
        /// The `changelog/version.txt` of the program's content roots (FindAppRelease), empty for a program without one: its version is the
        /// engine's. Not reflected: a package's file does not choose what the program is compared as
        String appVersion;
    };

    /// A release above the running program
    struct ReleaseOffer {
        String version;
        String url;          ///< `https://`, printable ASCII: it goes into a log line and to the browser
        uint64_t build = 0;  ///< 0 when the answer names none
    };

    inline constexpr size_t kMaxReleaseAnswerBytes = 64 * 1024;

    /// Reads an answer `{"version": "MAJOR.MINOR.PATCH", "url": "https://...", "build": <n>}`, `build` optional: none for a release that is
    /// not newer than this program, the reason for a text that is no such answer. @p ownBuild is 0 when this program's build is unknown;
    /// when both builds are known they decide, else the version does: against @p appVersion, and against the engine's when that is empty
    [[nodiscard]] std::expected<Optional<ReleaseOffer>, String> ParseReleaseAnswer(StringView text, uint64_t ownBuild, StringView appVersion);

    /// `ReleaseConfig.xml`; none without that config. While a project is open the program's file is read (OpenProgramConfig), never the project's
    [[nodiscard]] Optional<ReleaseSettings> ReadReleaseSettings(const ConfigManager& configs);

    /// What the check asks of the outside world; a test stands in for it, so that no test reaches the network or opens a browser
    class IReleaseServices {
    public:
        virtual ~IReleaseServices() = default;

        /// Starts to read the text at @p address without holding the caller
        [[nodiscard]] virtual std::expected<void, String> Ask(StringView address) = 0;
        /// None while the answer is on its way
        [[nodiscard]] virtual Optional<std::expected<String, String>> TakeAnswer() = 0;
        virtual void OpenLink(const String& url) = 0;
    };

    /// `curl` as a child process and the system's browser
    [[nodiscard]] UniquePtr<IReleaseServices> MakeDesktopReleaseServices();

    /**
     * @brief The one question a run of the program asks: is there a newer release than this one.
     *
     * The main menu's model drives it, but it is not the model's: a mode switch makes the models again and two bars hold one each, while the
     * address is asked once and the toast shown once. Every failure is one log line and no update. Main thread only.
     */
    class ReleaseCheck : public Singleton<ReleaseCheck> {
    public:
        /// Takes the place of the desktop's services; before Start
        void SetServices(UniquePtr<IReleaseServices> services) {
            _services = std::move(services);
        }

        /// Asks the address of @p settings; only the first call counts, and none means that there is nothing to ask
        void Start(const Optional<ReleaseSettings>& settings);

        [[nodiscard]] bool IsStarted() const {
            return _started;
        }

        /// Takes the answer once it is there, and tells the person of a newer release
        void Update();

        /// The address Start asked; empty when there was nothing to ask
        [[nodiscard]] const String& GetAddress() const {
            return _address;
        }

        /// Null until a newer release is known
        [[nodiscard]] const ReleaseOffer* GetOffer() const {
            return _offer ? &*_offer : nullptr;
        }

        /// Opens the page of the offer; nothing without one
        void OpenOffer();

    private:
        UniquePtr<IReleaseServices> _services;
        Optional<ReleaseOffer> _offer;
        String _address;
        String _appVersion;
        uint64_t _ownBuild = 0;
        bool _started = false;
        bool _waiting = false;
    };

}  // namespace BECore

#include "ExportAdb.h"

#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr StringView kAdbName = "adb";
        constexpr StringView kListHeader = "List of devices attached";
        constexpr StringView kModelKey = "model:";
        constexpr StringView kEmulatorSerialPrefix = "emulator-";
        constexpr StringView kNoDeviceReason = "no device or emulator is connected: plug a phone in with USB debugging on, or start an emulator";

        /// UTF-8 on every OS, unlike `SDL_getenv` on Windows; empty when the variable is not set
        String Variable(const char* name) {
            const char* const value = SDL_GetEnvironmentVariable(SDL_GetEnvironment(), name);
            return value != nullptr ? String(value) : String();
        }

        String UsualSdkFolder() {
#if defined(SDL_PLATFORM_WINDOWS)
            constexpr const char* kHome = "LOCALAPPDATA";
            constexpr StringView kSdk = "Android/Sdk";
#elif defined(SDL_PLATFORM_MACOS)
            constexpr const char* kHome = "HOME";
            constexpr StringView kSdk = "Library/Android/sdk";
#else
            constexpr const char* kHome = "HOME";
            constexpr StringView kSdk = "Android/Sdk";
#endif
            const String home = Variable(kHome);
            return home.empty() ? String() : Format("{}/{}", home, kSdk);
        }

        Optional<String>& AdbOfTest() {
            static Optional<String> adb;
            return adb;
        }

        /// The next word of @p line, which loses it
        StringView TakeWord(StringView& line) {
            line = AsciiText::TrimWhitespace(line);
            const size_t end = line.find_first_of(" \t");
            const StringView word = line.substr(0, end);
            line.remove_prefix(word.size());
            return word;
        }

    }  // namespace

    ExportAdbSources ReadExportAdbSources() {
        ExportAdbSources sources;
        sources.chosen = Variable("BAGI_ADB");
        sources.sdkFolders = {Variable("ANDROID_HOME"), Variable("ANDROID_SDK_ROOT"), UsualSdkFolder()};
        sources.onPath = FindProgram(kAdbName);
        return sources;
    }

    Optional<String> FindExportAdb(const ExportAdbSources& sources) {
        if (!sources.chosen.empty()) {
            // No folder to search: a name without one is no file
            return FindProgramIn(sources.chosen, {});
        }
        Vector<String> folders;
        for (const String& sdk : sources.sdkFolders) {
            if (!sdk.empty()) {
                folders.push_back(Format("{}/platform-tools", sdk));
            }
        }
        if (Optional<String> found = FindProgramIn(kAdbName, folders)) {
            return found;
        }
        return sources.onPath;
    }

    const Optional<String>& GetExportAdb() {
        if (const Optional<String>& replaced = AdbOfTest()) {
            static const Optional<String> none;
            return replaced->empty() ? none : replaced;
        }
        static const Optional<String> adb = FindExportAdb(ReadExportAdbSources());
        return adb;
    }

    void SetExportAdb(Optional<String> adb) {
        AdbOfTest() = eastl::move(adb);
    }

    StringView ExportAdbStateWord(ExportAdbState state) {
        switch (state) {
            case ExportAdbState::Device:
                return "device";
            case ExportAdbState::Unauthorized:
                return "unauthorized";
            case ExportAdbState::Offline:
                return "offline";
        }
        return {};
    }

    ExportAdbState ExportAdbStateOfWord(StringView word) {
        for (const ExportAdbState state : {ExportAdbState::Device, ExportAdbState::Unauthorized}) {
            if (word == ExportAdbStateWord(state)) {
                return state;
            }
        }
        return ExportAdbState::Offline;
    }

    StringView ExportAdbStateAdvice(ExportAdbState state) {
        switch (state) {
            case ExportAdbState::Device:
                return {};
            case ExportAdbState::Unauthorized:
                return "unlock it and allow USB debugging in the dialog on its screen";
            case ExportAdbState::Offline:
                return "plug it in again, or restart the device or the emulator";
        }
        return {};
    }

    Vector<ExportAdbDevice> ParseExportAdbDevices(StringView text) {
        Vector<ExportAdbDevice> devices;
        bool listed = false;
        for (const StringView raw : StringUtils::Split(text, '\n')) {
            StringView line = AsciiText::TrimWhitespace(raw);
            if (!listed) {
                listed = line.starts_with(kListHeader);
                continue;
            }
            const StringView serial = TakeWord(line);
            const StringView state = TakeWord(line);
            if (state.empty()) {
                continue;
            }
            ExportAdbDevice& device = devices.emplace_back();
            device.serial.assign(serial.data(), serial.size());
            device.state = ExportAdbStateOfWord(state);
            device.emulator = serial.starts_with(kEmulatorSerialPrefix);
            while (!line.empty()) {
                const StringView word = TakeWord(line);
                if (word.starts_with(kModelKey)) {
                    device.model.assign(word.data() + kModelKey.size(), word.size() - kModelKey.size());
                }
            }
        }
        return devices;
    }

    std::expected<Vector<ExportAdbDevice>, String> ListExportAdbDevices(const ExportStoredRunner& runTool, StringView adb, const std::atomic<bool>* cancel) {
        const StringView argv[] = {adb, "devices", "-l"};
        const auto result = runTool(argv, ToolRunLimits{.cancel = cancel});
        if (!result) {
            return std::unexpected(result.error());
        }
        if (result->exitCode != 0) {
            const StringView said = AsciiText::TrimWhitespace(result->standardError.empty() ? result->standardOutput : result->standardError);
            return std::unexpected(Format("adb devices failed ({}): {}", result->exitCode, said));
        }
        Vector<ExportAdbDevice> devices = ParseExportAdbDevices(result->standardOutput);
        if (devices.empty()) {
            return std::unexpected(String(kNoDeviceReason));
        }
        return devices;
    }

}  // namespace BECore

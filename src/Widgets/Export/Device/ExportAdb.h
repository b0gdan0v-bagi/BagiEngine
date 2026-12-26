#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Export/ExportLaunch.h>
#include <atomic>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Why nothing runs on a device of a computer without `adb`
    inline constexpr StringView kExportNoAdbReason = "no adb on this computer: install Android's platform-tools (or set BAGI_ADB to the file) and start the editor again";

    /// What the lookup of `adb` reads of the computer
    struct ExportAdbSources {
        /// `BAGI_ADB`: when it is set, this file or no `adb` at all
        String chosen;
        /// The Android SDK folders that may hold `platform-tools`, the first that has an `adb` winning
        Vector<String> sdkFolders;
        /// What the search of the `PATH` found, taken when no SDK folder has one
        Optional<String> onPath;
    };

    /// `BAGI_ADB`, then `ANDROID_HOME`, `ANDROID_SDK_ROOT` and the SDK folder of the OS, then the `PATH`
    [[nodiscard]] ExportAdbSources ReadExportAdbSources();

    [[nodiscard]] Optional<String> FindExportAdb(const ExportAdbSources& sources);

    /// The `adb` of this computer, or nothing. Looked for at the first call and kept for the run of the editor
    [[nodiscard]] const Optional<String>& GetExportAdb();

    /// Says what `GetExportAdb` answers, for a test: the program's path, or an empty one for a computer without it; nothing (the default) has it looked for
    void SetExportAdb(Optional<String> adb);

    CORE_ENUM(ExportAdbState, uint8_t, Device, Unauthorized, Offline)

    struct ExportAdbDevice {
        String serial;
        /// As `adb` writes it; empty for a device it could not ask
        String model;
        /// Only a `Device` one can be run on; every state `adb` has but these three reads as `Offline`
        ExportAdbState state = ExportAdbState::Offline;
        /// Told by the serial alone: an emulator reached over TCP says it only when asked
        bool emulator = false;
    };

    /// The word `adb` has for @p state
    [[nodiscard]] StringView ExportAdbStateWord(ExportAdbState state);

    /// The state of the word of `adb` @p word
    [[nodiscard]] ExportAdbState ExportAdbStateOfWord(StringView word);

    /// What the person has to do before a run on a device in @p state; empty for one that is ready
    [[nodiscard]] StringView ExportAdbStateAdvice(ExportAdbState state);

    /// The devices of the text of `adb devices -l`; what the server says of its own start is skipped
    [[nodiscard]] Vector<ExportAdbDevice> ParseExportAdbDevices(StringView text);

    /// Asks @p adb for its devices; never an empty list, the error says why there is none
    [[nodiscard]] std::expected<Vector<ExportAdbDevice>, String> ListExportAdbDevices(const ExportStoredRunner& runTool, StringView adb, const std::atomic<bool>* cancel = nullptr);

}  // namespace BECore

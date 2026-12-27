#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/Export/Device/ExportAdb.h>
#include <Widgets/Export/ExportLaunch.h>
#include <expected>

namespace BECore {

    /// A device of the computer, as the table of the Export window shows it
    struct ExportDeviceRow {
        BE_CLASS(ExportDeviceRow)

        /// What `export.runOnDevice` takes as its argument
        BE_REFLECT_FIELD String serial;
        BE_REFLECT_FIELD String model;
        /// The word of `adb`, with what the person has to do for one that is not ready
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD bool canRun = false;
    };

    /// What a run on a device needs to know of the APK of a project
    struct ExportDeviceApp {
        /// The Android package
        String package;
        /// The file name of the APK in the export's folder
        String apk;
    };

    /// Reads the settings the export of the project at @p folder takes, so it is read when the export starts; the error says what is wrong in them
    [[nodiscard]] std::expected<ExportDeviceApp, String> ReadExportDeviceApp(const Path& folder);

    /**
     * @brief The devices and the last run on one, as the Export window holds them: the list is a process of its own, so it never holds up an export
     *
     * The run is the window's own operation, whose process the window's model holds; this keeps what its report said.
     */
    class ExportDevice {
    public:
        /// Starts a list of the devices of @p adb with its lines written to @p log, which is replaced; nothing while one runs
        void StartList(IExportLauncher& launcher, StringView adb, StringView log);
        /// Takes the end of a list; true when it ended now. Allocates nothing while it runs
        [[nodiscard]] bool PollList();

        [[nodiscard]] bool IsListing() const {
            return _list != nullptr;
        }

        /// Whether a list has ended
        [[nodiscard]] bool IsListed() const {
            return _listed;
        }

        [[nodiscard]] const Vector<ExportAdbDevice>& GetDevices() const {
            return _devices;
        }

        /// Why there is no device to name; empty while there is one, or before a list ended
        [[nodiscard]] const String& GetListProblem() const {
            return _listProblem;
        }

        /// Forgets the run before; the next one writes its picture to @p screenshot
        void BeginRun(StringView screenshot);
        /// Takes the report of a run that ended, one that is no report being dropped
        void EndRun(StringView report);

        /// The line of the last run, empty without one
        [[nodiscard]] const String& GetReport() const {
            return _report;
        }

        /// The last run in words, a few lines; empty without one
        [[nodiscard]] const String& GetSummary() const {
            return _summary;
        }

        /// Why the last run failed; empty when it did not
        [[nodiscard]] const String& GetError() const {
            return _error;
        }

        /// What the last run ran on
        [[nodiscard]] const String& GetModel() const {
            return _model;
        }

        /// The picture of the last run; empty without one
        [[nodiscard]] const String& GetScreenshot() const {
            return _screenshot;
        }

        /// What the numbers and the picture of an emulator do not say; empty for a phone
        [[nodiscard]] const String& GetNote() const {
            return _note;
        }

    private:
        UniquePtr<IExportProcess> _list;
        Vector<ExportAdbDevice> _devices;
        String _listProblem;
        String _report;
        String _summary;
        String _error;
        String _model;
        String _screenshot;
        /// Where the run that goes writes its picture
        String _picturePath;
        String _note;
        bool _listed = false;
    };

}  // namespace BECore

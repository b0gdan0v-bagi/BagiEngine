#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Export/ExportProject.h>
#include <expected>

namespace BECore {

    // What a project folder says about its APK: `android/app.json`, `android/icon.png` and the `android` section of `permissions.json`.
    // `tools/export/android_project.py` and `app_permissions.py` read the same for the script, so the two change together;
    // `tools/export/tests/android_settings_cases.json` holds both to the same settings and refusals

    CORE_ENUM(ExportAndroidOrientation, uint8_t, Landscape, Portrait, All)

    /// A `uses-permission` the project adds to the manifest
    struct ExportAndroidPermission {
        String name;
        Optional<uint32_t> maxSdk;
        bool neverForLocation = false;
    };

    /// A `uses-feature` the project adds to the manifest
    struct ExportAndroidFeature {
        String name;
        bool required = true;
    };

    /// The settings of a project's APK, defaults filled in
    struct ExportAndroidSettings {
        String package;
        /// The name under the icon
        String label;
        ExportAndroidOrientation orientation = ExportAndroidOrientation::Landscape;
        /// A phone never takes one lower than the installed app's
        uint32_t versionCode = 1;
        String versionName;
        /// The launcher icon, a square PNG; none keeps the player's
        Optional<Path> icon;
        /// Both in the file's order
        Vector<ExportAndroidPermission> permissions;
        Vector<ExportAndroidFeature> features;
    };

    /**
     * @brief The settings of the APK of @p project; reads only. An error sentence names the file and what is wrong in it.
     *
     * The `apple` section of `permissions.json` is ReadExportProject's, which made @p project. A name the player's manifest declares itself is
     * refused where that manifest is rewritten (ExportAndroidManifest.h)
     */
    [[nodiscard]] std::expected<ExportAndroidSettings, String> ReadExportAndroidSettings(const ExportProject& project);

    /// Whether @p text is an Android package name; one that is holds nothing a shell of a device reads as its own
    [[nodiscard]] bool IsExportAndroidPackageName(StringView text);

}  // namespace BECore

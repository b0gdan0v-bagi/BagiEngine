#include "ExportAndroidProject.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/EngineVersion.h>
#include <Widgets/ArtGen/ArtGenAccept.h>

namespace BECore {

    namespace {

        constexpr StringView kSettingsFile = "android/app.json";
        constexpr StringView kIconFile = "android/icon.png";
        constexpr StringView kSettingKeys[] = {"package", "label", "orientation", "versionCode", "versionName"};
        /// Below the greatest version code of Google Play, so an app can still go to the store later
        constexpr int64_t kVersionCodeLimit = 2'100'000'000;

        struct OrientationName {
            StringView name;
            ExportAndroidOrientation orientation;
        };
        constexpr OrientationName kOrientations[] = {{"landscape", ExportAndroidOrientation::Landscape}, {"portrait", ExportAndroidOrientation::Portrait}, {"all", ExportAndroidOrientation::All}};

        constexpr StringView kTopKeys[] = {"android", "apple"};
        constexpr StringView kAndroidKeys[] = {"permissions", "features"};
        constexpr StringView kPermissionKeys[] = {"name", "maxSdkVersion", "neverForLocation"};
        constexpr StringView kFeatureKeys[] = {"name", "required"};

        /// Two or more dot-separated names of ASCII letters, digits and `_`, each starting with a letter, or with `_` too
        bool IsDottedName(StringView text, bool underscoreStarts) {
            size_t parts = 0;
            size_t start = 0;
            while (true) {
                const size_t dot = text.find('.', start);
                const StringView part = text.substr(start, dot == StringView::npos ? StringView::npos : dot - start);
                if (part.empty() || !(AsciiText::IsAlpha(part.front()) || (underscoreStarts && part.front() == '_'))) {
                    return false;
                }
                for (const char letter : part) {
                    if (!AsciiText::IsAlpha(letter) && !AsciiText::IsDigit(letter) && letter != '_') {
                        return false;
                    }
                }
                ++parts;
                if (dot == StringView::npos) {
                    return parts >= 2;
                }
                start = dot + 1;
            }
        }

        using TakeEntry = FunctionRef<std::expected<void, String>(StringView place, const String& name, const JsonView& entry)>;

        /// Calls @p take for each object of the list @p list: its name is an Android name and is there once
        std::expected<void, String> ForEachEntry(const JsonView& list, StringView where, Span<const StringView> keys, TakeEntry take) {
            if (!list.IsArray()) {
                return std::unexpected(Format("{} must be a list", where));
            }
            Vector<String> names;
            size_t index = 0;
            for (const JsonView entry : list.Items()) {
                const String place = Format("{}[{}]", where, index++);
                if (auto checked = CheckExportJsonObject(entry, place, keys); !checked) {
                    return checked;
                }
                String name;
                const Optional<JsonView> named = entry.Find("name");
                if (!named || !named->ReadText(name) || !IsDottedName(name, true)) {
                    return std::unexpected(Format("{}.name must be a dot-separated name like android.permission.CAMERA", place));
                }
                if (eastl::find(names.begin(), names.end(), name) != names.end()) {
                    return std::unexpected(Format("{} is twice in {}", name, where));
                }
                names.push_back(name);
                if (auto taken = take(place, name, entry); !taken) {
                    return taken;
                }
            }
            return {};
        }

        std::expected<bool, String> ReadFlag(const JsonView& entry, StringView key, bool fallback, StringView place) {
            const Optional<JsonView> value = entry.Find(key);
            if (!value) {
                return fallback;
            }
            const Optional<bool> flag = value->AsBool();
            if (!flag) {
                return std::unexpected(Format("{}.{} must be true or false", place, key));
            }
            return *flag;
        }

        std::expected<void, String> ReadPermission(StringView place, const String& name, const JsonView& entry, Vector<ExportAndroidPermission>& out) {
            ExportAndroidPermission permission{.name = name};
            // A `null` is not "no limit": only a missing key is
            if (const Optional<JsonView> value = entry.Find("maxSdkVersion")) {
                const Optional<int64_t> limit = value->AsInt64();
                if (!limit || *limit < 1 || *limit > UINT32_MAX) {
                    return std::unexpected(Format("{}.maxSdkVersion must be a whole number of 1 or more", place));
                }
                permission.maxSdk = static_cast<uint32_t>(*limit);
            }
            const auto neverForLocation = ReadFlag(entry, "neverForLocation", false, place);
            if (!neverForLocation) {
                return std::unexpected(neverForLocation.error());
            }
            permission.neverForLocation = *neverForLocation;
            out.push_back(eastl::move(permission));
            return {};
        }

        std::expected<void, String> ReadAndroidSection(const JsonView& top, ExportAndroidSettings& settings) {
            if (auto checked = CheckExportJsonObject(top, "the file", kTopKeys); !checked) {
                return checked;
            }
            const Optional<JsonView> android = top.Find("android");
            if (!android) {
                return {};
            }
            if (auto checked = CheckExportJsonObject(*android, "android", kAndroidKeys); !checked) {
                return checked;
            }
            if (const Optional<JsonView> permissions = android->Find("permissions")) {
                const auto read = ForEachEntry(*permissions, "android.permissions", kPermissionKeys,
                                               [&settings](StringView place, const String& name, const JsonView& entry) { return ReadPermission(place, name, entry, settings.permissions); });
                if (!read) {
                    return read;
                }
            }
            if (const Optional<JsonView> features = android->Find("features")) {
                return ForEachEntry(*features, "android.features", kFeatureKeys, [&settings](StringView place, const String& name, const JsonView& entry) -> std::expected<void, String> {
                    const auto required = ReadFlag(entry, "required", true, place);
                    if (!required) {
                        return std::unexpected(required.error());
                    }
                    settings.features.push_back(ExportAndroidFeature{.name = name, .required = *required});
                    return {};
                });
            }
            return {};
        }

        std::expected<void, String> ReadDeclarations(const Path& project, ExportAndroidSettings& settings) {
            const Path file = project / kExportPermissionsFile;
            String text;
            JsonTape tape;
            const auto present = ReadExportJson(file, text, tape);
            if (!present) {
                return std::unexpected(present.error());
            }
            if (!*present) {
                return {};
            }
            if (auto read = ReadAndroidSection(JsonView(tape, 0), settings); !read) {
                return std::unexpected(Format("'{}': {}", file.View(), read.error()));
            }
            return {};
        }

        /// The text of the key @p key of the settings, none without the key
        std::expected<Optional<String>, String> ReadSettingText(const JsonView& object, StringView key, StringView file) {
            const Optional<JsonView> value = object.Find(key);
            if (!value) {
                return Optional<String>{};
            }
            String text;
            if (!value->ReadText(text) || !IsExportSettingText(text)) {
                return std::unexpected(Format("{}: {} must be a text on one line, not blank", file, key));
            }
            return Optional<String>{eastl::move(text)};
        }

        std::expected<void, String> ReadSettings(const JsonView& object, StringView file, ExportAndroidSettings& settings) {
            auto package = ReadSettingText(object, "package", file);
            if (!package) {
                return std::unexpected(package.error());
            }
            if (*package) {
                if (!IsDottedName(**package, false)) {
                    return std::unexpected(
                        Format("{}: package '{}' is no Android package name (two or more dot-separated names of letters, digits and _, each starting with a letter)", file, **package));
                }
                settings.package = eastl::move(**package);
            }
            auto label = ReadSettingText(object, "label", file);
            if (!label) {
                return std::unexpected(label.error());
            }
            if (*label) {
                settings.label = eastl::move(**label);
            }
            if (const Optional<JsonView> value = object.Find("orientation")) {
                const auto found = eastl::find_if(eastl::begin(kOrientations), eastl::end(kOrientations), [&value](const OrientationName& entry) { return value->TextEquals(entry.name); });
                if (found == eastl::end(kOrientations)) {
                    return std::unexpected(Format("{}: orientation must be one of landscape, portrait, all", file));
                }
                settings.orientation = found->orientation;
            }
            if (const Optional<JsonView> value = object.Find("versionCode")) {
                const Optional<int64_t> code = value->AsInt64();
                if (!code || *code <= 0 || *code >= kVersionCodeLimit) {
                    return std::unexpected(Format("{}: versionCode must be a whole number from 1 to {}", file, kVersionCodeLimit - 1));
                }
                settings.versionCode = static_cast<uint32_t>(*code);
            }
            auto versionName = ReadSettingText(object, "versionName", file);
            if (!versionName) {
                return std::unexpected(versionName.error());
            }
            if (*versionName) {
                settings.versionName = eastl::move(**versionName);
            }
            return {};
        }

        std::expected<Optional<Path>, String> ReadIcon(const Path& project) {
            Path icon = project / kIconFile;
            if (!GetFileInfo(icon)) {
                return Optional<Path>{};
            }
            const auto size = ReadPngSize(icon);
            if (!size || size->first == 0 || size->second == 0) {
                return std::unexpected(Format("{} is no PNG", icon.View()));
            }
            if (size->first != size->second) {
                return std::unexpected(Format("{} must be square, not {}x{}", icon.View(), size->first, size->second));
            }
            return Optional<Path>{eastl::move(icon)};
        }

    }  // namespace

    bool IsExportAndroidPackageName(StringView text) {
        return IsDottedName(text, false);
    }

    std::expected<ExportAndroidSettings, String> ReadExportAndroidSettings(const ExportProject& project) {
        ExportAndroidSettings settings;
        if (auto read = ReadDeclarations(project.folder, settings); !read) {
            return std::unexpected(read.error());
        }
        settings.package = ExportBundleId(project.name);
        settings.label = project.title;
        settings.versionName.assign(kEngineVersion.data(), kEngineVersion.size());

        const Path file = project.folder / kSettingsFile;
        String text;
        JsonTape tape;
        const auto present = ReadExportJson(file, text, tape);
        if (!present) {
            return std::unexpected(present.error());
        }
        if (*present) {
            const JsonView object(tape, 0);
            if (auto checked = CheckExportJsonObject(object, file.View(), kSettingKeys); !checked) {
                return std::unexpected(checked.error());
            }
            if (auto read = ReadSettings(object, file.View(), settings); !read) {
                return std::unexpected(read.error());
            }
        }

        auto icon = ReadIcon(project.folder);
        if (!icon) {
            return std::unexpected(icon.error());
        }
        settings.icon = eastl::move(*icon);
        return settings;
    }

}  // namespace BECore

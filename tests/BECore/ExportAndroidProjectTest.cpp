#include <BECore/ExportWebCases.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/ExportAndroidProject.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Path AndroidCaseFile(StringView name) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "export" / "tests" / name;
        }

        /// The start of a PNG, which is all a reader of its size takes
        String PngHeader(uint32_t width, uint32_t height) {
            constexpr StringView kStart("\x89PNG\r\n\x1a\n\x00\x00\x00\x0DIHDR", 16);
            String header(kStart.data(), kStart.size());
            for (const uint32_t value : {width, height}) {
                for (int shift = 24; shift >= 0; shift -= 8) {
                    header.push_back(static_cast<char>(value >> shift));
                }
            }
            return header;
        }

        uint64_t CaseNumber(const JsonView& entry, StringView key) {
            const Optional<JsonView> value = entry.Find(key);
            return value ? value->AsUint64().value_or(0) : 0;
        }

        bool CaseFlag(const JsonView& entry, StringView key) {
            const Optional<JsonView> value = entry.Find(key);
            return value && value->AsBool().value_or(false);
        }

        std::expected<ExportAndroidSettings, String> ReadProjectSettings(const Path& folder) {
            const auto project = ReadExportProject(folder);
            if (!project) {
                return std::unexpected(project.error());
            }
            return ReadExportAndroidSettings(*project);
        }

        void ExpectSettings(const ExportAndroidSettings& settings, const JsonView& expected) {
            EXPECT_EQ(settings.package, CaseText(expected, "package"));
            EXPECT_EQ(settings.label, CaseText(expected, "label"));
            const String orientation = CaseText(expected, "orientation");
            EXPECT_EQ(settings.orientation, orientation == "portrait" ? ExportAndroidOrientation::Portrait
                                            : orientation == "all"    ? ExportAndroidOrientation::All
                                                                      : ExportAndroidOrientation::Landscape);
            EXPECT_EQ(settings.versionCode, CaseNumber(expected, "versionCode"));
            const String versionName = CaseText(expected, "versionName");
            EXPECT_EQ(settings.versionName, versionName.empty() ? String(kEngineVersion.data(), kEngineVersion.size()) : versionName);
            EXPECT_EQ(settings.icon.has_value(), CaseFlag(expected, "icon"));

            size_t index = 0;
            if (const Optional<JsonView> permissions = expected.Find("permissions")) {
                for (const JsonView entry : permissions->Items()) {
                    ASSERT_LT(index, settings.permissions.size());
                    const ExportAndroidPermission& permission = settings.permissions[index++];
                    EXPECT_EQ(permission.name, CaseText(entry, "name"));
                    EXPECT_EQ(permission.maxSdk.value_or(0), CaseNumber(entry, "maxSdkVersion"));
                    EXPECT_EQ(permission.neverForLocation, CaseFlag(entry, "neverForLocation"));
                }
            }
            EXPECT_EQ(settings.permissions.size(), index);
            index = 0;
            if (const Optional<JsonView> features = expected.Find("features")) {
                for (const JsonView entry : features->Items()) {
                    ASSERT_LT(index, settings.features.size());
                    const ExportAndroidFeature& feature = settings.features[index++];
                    EXPECT_EQ(feature.name, CaseText(entry, "name"));
                    EXPECT_EQ(feature.required, CaseFlag(entry, "required"));
                }
            }
            EXPECT_EQ(settings.features.size(), index);
        }

    }  // namespace

    TEST(ExportAndroidProjectTest, AProjectSaysOfItsApkWhatTheExportScriptReads) {
        const String text = ReadFile(AndroidCaseFile("android_settings_cases.json"));
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        const JsonView cases(tape, 0);
        ASSERT_GT(cases.Size(), 0u);

        for (const JsonView entry : cases.Items()) {
            const String title = CaseText(entry, "name");
            SCOPED_TRACE(title.c_str());
            const TestTempFolder folder{"export_android_project"};
            const Path project(folder.PathOf("project"));
            const String name = CaseText(entry, "project");
            WriteFile(project / "project.xml", Format("<project name=\"{}\" startScene=\"Menu\"/>", name.empty() ? String("Sky Fort") : name));
            WriteFile(project / "config/SceneConfig.xml", "<SceneManager><scenes><scene type=\"Scene\" name=\"Menu\"/></scenes></SceneManager>");
            ASSERT_NO_FATAL_FAILURE(WriteCaseProject(project, entry));
            if (const Optional<JsonView> size = entry.Find("icon")) {
                Vector<uint32_t> sides;
                for (const JsonView side : size->Items()) {
                    sides.push_back(static_cast<uint32_t>(side.AsUint64().value_or(0)));
                }
                ASSERT_EQ(sides.size(), 2u);
                WriteFile(project / "android/icon.png", PngHeader(sides[0], sides[1]));
            }

            const auto settings = ReadProjectSettings(project);

            if (const String refused = CaseText(entry, "refused"); !refused.empty()) {
                ASSERT_FALSE(settings.has_value());
                const String file = CaseText(entry, "file");
                EXPECT_NE(settings.error().find(refused), String::npos) << settings.error().c_str();
                EXPECT_NE(settings.error().find(file), String::npos) << settings.error().c_str();
                continue;
            }
            ASSERT_TRUE(settings.has_value()) << settings.error().c_str();
            const Optional<JsonView> expected = entry.Find("expected");
            ASSERT_TRUE(expected.has_value());
            ASSERT_NO_FATAL_FAILURE(ExpectSettings(*settings, *expected));
        }
    }

}  // namespace BECore::Tests

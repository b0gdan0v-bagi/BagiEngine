#include <BECore/Control/JsonViewOps.h>
#include <BECore/ExportWebCases.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/Export/ExportWebApp.h>

namespace BECore::Tests {

    namespace {

        /// The names in `icons/` of @p page with their pixel sizes are those of the case
        void ExpectIcons(const Path& page, const JsonView& icons) {
            Vector<String> found;
            const auto walked = WalkDirectory((page / "icons").View(), WalkMode::Folder, [&found](StringView name, FileKind) {
                found.emplace_back(name.data(), name.size());
                return true;
            });
            ASSERT_TRUE(walked.has_value()) << walked.error().c_str();
            ASSERT_EQ(found.size(), icons.Size());
            String name;
            for (const JsonMember member : icons.Members()) {
                ASSERT_TRUE(member.key.ReadText(name) && member.value.AsUint64());
                SCOPED_TRACE(name.c_str());
                const auto size = ReadPngSize(page / "icons" / name);
                ASSERT_TRUE(size.has_value());
                EXPECT_EQ(size->first, *member.value.AsUint64());
                EXPECT_EQ(size->second, *member.value.AsUint64());
            }
        }

    }  // namespace

    TEST(ExportWebAppTest, TheAppFileGivesTheManifestAndIconsOfTheExportScript) {
        const ExportWebCases cases;
        const JsonView list = cases.Section("webApp");
        ASSERT_GT(list.Size(), 0u);
        for (const JsonView entry : list.Items()) {
            const String name = CaseText(entry, "name");
            SCOPED_TRACE(name.c_str());
            TestTempFolder folder{"export_web_app"};
            const Path project(folder.PathOf("project"));
            ASSERT_NO_FATAL_FAILURE(WriteCaseProject(project, entry));
            if (entry.Find("app")) {
                WriteFile(project / "web" / "app.json", CaseText(entry, "app"));
            }
            const String defaultName = entry.Find("defaultName") ? CaseText(entry, "defaultName") : String("Game");

            const auto app = ReadExportWebApp(project, StringView(defaultName.data(), defaultName.size()));

            if (entry.Find("refused")) {
                const String part = CaseText(entry, "refused");
                ASSERT_FALSE(app.has_value());
                EXPECT_NE(app.error().find(part), String::npos) << app.error().c_str();
                continue;
            }
            ASSERT_TRUE(app.has_value()) << app.error().c_str();
            const Path page(folder.PathOf("page"));
            MakeDirectory(page);
            // Left by the page that was copied: not the project's
            WriteFile(page / "icons" / "stale.png", "old");

            const auto written = WriteExportWebApp(*app, page);

            ASSERT_TRUE(written.has_value()) << written.error().c_str();
            const String manifest = ReadFile(page / "manifest.webmanifest");
            JsonTape tape;
            ASSERT_TRUE(tape.Parse(manifest).has_value()) << manifest.c_str();
            ASSERT_TRUE(entry.Find("manifest") && entry.Find("icons"));
            EXPECT_TRUE(JsonEquals(JsonView(tape, 0), *entry.Find("manifest"))) << manifest.c_str();
            ASSERT_NO_FATAL_FAILURE(ExpectIcons(page, *entry.Find("icons")));
            ASSERT_EQ(written->size(), entry.Find("icons")->Size() + 1);
            for (const String& file : *written) {
                EXPECT_TRUE(IsFile(page / file)) << file.c_str();
            }
        }
    }

    TEST(ExportWebAppTest, IconsAreTheProjectsBytesAndTheFlatOnesAreOfTheThemeColor) {
        TestTempFolder folder{"export_web_app_bytes"};
        const Path project(folder.PathOf("project"));
        WriteFile(project / "web" / "app.json", "{\"theme_color\": \"#102030\"}");
        const Path page(folder.PathOf("page"));
        MakeDirectory(page);

        auto app = ReadExportWebApp(project, "Game");
        ASSERT_TRUE(app.has_value()) << app.error().c_str();
        ASSERT_TRUE(WriteExportWebApp(*app, page).has_value());

        const Vector<uint8_t> flat = ReadFileBytes(page / "icons" / "icon-192.png");
        const auto image = DecodePngImage(Span<const uint8_t>(flat.data(), flat.size()), 192);
        ASSERT_TRUE(image.has_value()) << image.error().c_str();
        ASSERT_GE(image->pixels.size(), 4u);
        EXPECT_EQ(Vector<uint8_t>(image->pixels.begin(), image->pixels.begin() + 4), (Vector<uint8_t>{0x10, 0x20, 0x30, 0xFF}));

        ASSERT_NO_FATAL_FAILURE(WriteSquarePng(project / "web" / "small.png", 8));
        ASSERT_NO_FATAL_FAILURE(WriteSquarePng(project / "web" / "big.png", 16));
        WriteFile(project / "web" / "app.json", "{\"icons\": [{\"src\": \"small.png\"}, {\"src\": \"big.png\"}]}");
        app = ReadExportWebApp(project, "Game");
        ASSERT_TRUE(app.has_value()) << app.error().c_str();
        ASSERT_TRUE(WriteExportWebApp(*app, page).has_value());

        EXPECT_EQ(ReadFile(page / "icons" / "small.png"), ReadFile(project / "web" / "small.png"));
        EXPECT_EQ(ReadFile(page / "icons" / "apple-touch-icon.png"), ReadFile(project / "web" / "big.png"));
    }

}  // namespace BECore::Tests

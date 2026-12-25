#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/ExportProject.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScenes = "<SceneManager><scenes><scene name=\"Menu\"/><scene name=\"Level\"/></scenes></SceneManager>";

        class ExportProjectTest : public ::testing::Test {
        protected:
            ExportProjectTest() {
                Write("project.xml", "<?xml version=\"1.0\"?>\n<project name=\"My: Game\" startScene=\"Level\"/>\n");
                Write("config/SceneConfig.xml", kScenes);
            }

            void Write(StringView name, StringView text) {
                WriteFile(_project / name, text);
            }

            std::expected<ExportProject, String> Read() const {
                return ReadExportProject(_project);
            }

            /// The project is refused and the sentence holds @p part
            void ExpectRefused(StringView part) const {
                const auto read = Read();
                ASSERT_FALSE(read.has_value()) << "expected a refusal about " << part.data();
                EXPECT_NE(read.error().find(part.data(), 0, part.size()), String::npos) << read.error().c_str();
            }

            TestTempFolder _folder{"export_project"};
            Path _project{Path(_folder.PathOf("project"))};
        };

    }  // namespace

    TEST_F(ExportProjectTest, NamesAreThoseOfTheExportScript) {
        const Path cases = Path(__FILE__).Parent().Parent().Parent() / "tools" / "export" / "tests" / "name_cases.json";
        const String text = ReadFile(cases);
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        const JsonView list(tape, 0);
        ASSERT_GT(list.Size(), 0u);

        String name;
        String program;
        String bundleId;
        for (const JsonView entry : list.Items()) {
            ASSERT_TRUE(entry.Find("name") && entry.Find("name")->ReadText(name));
            SCOPED_TRACE(name.c_str());
            const auto made = ExportProgramName(name);
            if (entry.Find("refused")) {
                EXPECT_FALSE(made.has_value()) << made->c_str();
                continue;
            }
            ASSERT_TRUE(made.has_value()) << made.error().c_str();
            ASSERT_TRUE(entry.Find("program") && entry.Find("program")->ReadText(program));
            ASSERT_TRUE(entry.Find("bundleId") && entry.Find("bundleId")->ReadText(bundleId));
            EXPECT_EQ(*made, program);
            EXPECT_EQ(ExportBundleId(program), bundleId);
        }
    }

    TEST_F(ExportProjectTest, AProjectIsReadWithItsNameStartSceneAndUsageTextsInOrder) {
        Write("permissions.json", "\xEF\xBB\xBF{\"android\": {\"anything\": 1}, \"apple\": {\"usage\": {\"NSMicrophoneUsageDescription\": \"To sing.\", "
                                  "\"NFCReaderUsageDescription\": \"To read a tag.\"}}}");
        // What no package takes is not looked at
        Write("config/.old.slang", "float4 main();");

        const auto read = Read();

        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        EXPECT_EQ(read->name, "My Game");
        EXPECT_EQ(read->startScene, "Level");
        ASSERT_EQ(read->usage.size(), 2u);
        EXPECT_EQ(read->usage[0].key, "NSMicrophoneUsageDescription");
        EXPECT_EQ(read->usage[0].text, "To sing.");
        EXPECT_EQ(read->usage[1].key, "NFCReaderUsageDescription");
    }

    TEST_F(ExportProjectTest, AFolderThatCanBeNoAppIsRefusedNamingTheFile) {
        RemoveFileIfPresent(_project / "project.xml");
        ExpectRefused("project.xml");
        Write("project.xml", "<game name=\"A\" startScene=\"Menu\"/>");
        ExpectRefused("project.xml");
        Write("project.xml", "<project name=\"A\" startScene=\"\"/>");
        ExpectRefused("project.xml");
        Write("project.xml", "<project name=\"A\" startScene=\"Shop\"/>");
        ExpectRefused("startScene 'Shop'");
        Write("project.xml", "<project name=\"Editor\" startScene=\"Menu\"/>");
        ExpectRefused("Editor");

        Write("project.xml", "<project name=\"A\" startScene=\"Menu\"/>");
        Write("config/SceneConfig.xml", "<SceneManager><scenes>");
        ExpectRefused("SceneConfig.xml");
        RemoveFileIfPresent(_project / "config" / "SceneConfig.xml");
        ExpectRefused("SceneConfig.xml");
    }

    TEST_F(ExportProjectTest, AShaderAnywhereBelowConfigIsRefused) {
        for (const StringView name : {StringView("config/a.shader"), StringView("config/fx/deep/b.slang"), StringView("config/fx/c.SLANGH")}) {
            Write(name, "x");
            ExpectRefused(PathFilename(name));
            RemoveFileIfPresent(_project / name);
        }

// A link needs a right that a Windows account may not have
#ifndef _WIN32
        const Path shared = Path(_folder.PathOf("shared"));
        WriteFile(shared / "linked.slang", "x");
        CreateSymlink(_project / "config" / "shared", shared);
        ExpectRefused("linked.slang");
#endif
    }

    TEST_F(ExportProjectTest, APermissionsFileThatWouldDropOrBreakAUsageTextIsRefused) {
        for (const StringView text : {
                 StringView("{"),
                 StringView("[]"),
                 StringView("{\"aple\": {}}"),
                 StringView("{\"apple\": {\"usages\": {}}}"),
                 StringView("{\"apple\": {\"usage\": []}}"),
                 StringView("{\"apple\": {\"usage\": {\"CFBundleIdentifier\": \"x\"}}}"),
                 StringView("{\"apple\": {\"usage\": {\"NS</key>UsageDescription\": \"x\"}}}"),
                 StringView("{\"apple\": {\"usage\": {\"NSCameraUsageDescription\": \" \\u00a0\"}}}"),
                 StringView("{\"apple\": {\"usage\": {\"NSCameraUsageDescription\": \"two\\nlines\"}}}"),
                 StringView("{\"apple\": {\"usage\": {\"NSCameraUsageDescription\": 1}}}"),
                 StringView("{\"apple\": {\"usage\": {\"NSCameraUsageDescription\": \"a\", \"NSCameraUsageDescription\": \"b\"}}}"),
             }) {
            SCOPED_TRACE(text.data());
            Write("permissions.json", text);
            ExpectRefused("permissions.json");
        }
    }

}  // namespace BECore::Tests

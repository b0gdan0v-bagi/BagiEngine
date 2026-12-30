#include <BECore/ExportWebCases.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportStreamed.h>

namespace BECore::Tests {

    TEST(ExportStreamedTest, AShaderSourceIsToldByItsExtensionAlone) {
        EXPECT_TRUE(IsExportShaderSource("shaders/Sprite.slang"));
        EXPECT_TRUE(IsExportShaderSource("streamed/Common.slangh"));
        EXPECT_FALSE(IsExportShaderSource("shaders/Sprite.shader"));
        EXPECT_FALSE(IsExportShaderSource("shaders/Sprite.SLANG"));
        EXPECT_FALSE(IsExportShaderSource("slang/notes.txt"));
    }

    TEST(ExportStreamedTest, ALinkThatLeadsNowhereInAStreamedFolderIsRefused) {
#ifdef PLATFORM_WINDOWS
        GTEST_SKIP() << "making a link needs a right of its own on Windows";
#endif
        TestTempFolder folder{"export_streamed"};
        const Path project(folder.PathOf("project"));
        const Path link = project / "config" / "streamed" / "gone.xml";
        WriteFile(project / "config" / "streamed" / "Level.xml", "<node name=\"Level\"/>\n");
        CreateSymlink(link, project / "missing.xml");

        const auto streamed = ReadExportStreamed(project);

        ASSERT_FALSE(streamed.has_value());
        EXPECT_EQ(streamed.error(), UnreadableExportContent(link).error());
    }

    TEST(ExportStreamedTest, AStreamedFolderThatIsALinkToNowhereIsRefused) {
#ifdef PLATFORM_WINDOWS
        GTEST_SKIP() << "making a link needs a right of its own on Windows";
#endif
        for (const StringView mount : {StringView("config"), StringView("assets")}) {
            SCOPED_TRACE(mount.data());
            TestTempFolder folder{"export_streamed"};
            const Path project(folder.PathOf("project"));
            const Path link = project / mount / "streamed";
            WriteFile(project / "config" / "kept.txt", "kept");
            WriteFile(project / "assets" / "kept.txt", "kept");
            CreateSymlink(link, project / "missing");

            const auto streamed = ReadExportStreamed(project);

            ASSERT_FALSE(streamed.has_value());
            EXPECT_EQ(streamed.error(), UnreadableExportContent(link).error());
        }
    }

    TEST(ExportStreamedTest, AFileInThePlaceOfAStreamedFolderIsRefused) {
        TestTempFolder folder{"export_streamed"};
        const Path project(folder.PathOf("project"));
        const Path file = project / "assets" / "streamed";
        WriteFile(project / "config" / "kept.txt", "kept");
        WriteFile(file, "no folder");

        const auto streamed = ReadExportStreamed(project);

        ASSERT_FALSE(streamed.has_value());
        EXPECT_EQ(streamed.error(), UnreadableExportContent(file).error());
    }

    TEST(ExportStreamedTest, TheSplitOfAProjectIsThatOfTheExportScript) {
        const ExportWebCases cases;
        const JsonView list = cases.Section("streamed");
        ASSERT_GT(list.Size(), 0u);
        for (const JsonView entry : list.Items()) {
            const String name = CaseText(entry, "name");
            SCOPED_TRACE(name.c_str());
            TestTempFolder folder{"export_streamed"};
            const Path project(folder.PathOf("project"));
            ASSERT_NO_FATAL_FAILURE(WriteCaseProject(project, entry));

            const auto streamed = ReadExportStreamed(project);

            if (entry.Find("refused")) {
                ASSERT_FALSE(streamed.has_value());
                EXPECT_EQ(streamed.error(), WithProject(CaseText(entry, "refused"), project));
                continue;
            }
            ASSERT_TRUE(streamed.has_value()) << streamed.error().c_str();
            Vector<String> published;
            for (const ExportStreamedFile& file : streamed->files) {
                published.push_back(Format("{}/{}", kExportStreamedFolder, file.path));
            }
            Vector<String> expected;
            String path;
            ASSERT_TRUE(entry.Find("published"));
            for (const JsonView item : entry.Find("published")->Items()) {
                ASSERT_TRUE(item.ReadText(path));
                expected.push_back(path);
            }
            EXPECT_EQ(published, expected);
            EXPECT_EQ(streamed->index, CaseText(entry, "index"));
        }
    }

}  // namespace BECore::Tests

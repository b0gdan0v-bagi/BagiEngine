// What the editor's MCP server says the program is: where the name comes from, and that a project's text cannot shape the instructions.

#include <BECore/Mcp/McpAppIdentity.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    class McpAppIdentityTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        /// A manifest whose name and description are the XML attribute texts @p name and @p description
        static void WriteManifest(const Path& root, StringView name, StringView description = "") {
            WriteFile(root / "project.xml", Format(R"(<project name="{}" startScene="main" description="{}"/>)", name, description));
        }

        TestTempFolder _engine{"McpIdentityEngine"};
        TestTempFolder _app{"McpIdentityApp"};
        TestTempFolder _project{"McpIdentityProject"};
        Vector<Path> _programRoots{_engine.Root(), _app.Root()};
        Vector<Path> _contentRoots{_engine.Root(), _app.Root(), _project.Root()};
    };

    TEST_F(McpAppIdentityTest, TheNameIsTheManifestsElseTheWindowTitleElseTheApp) {
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "Window", "App").name, "Window");
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "", "App").name, "App");
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "\" \\ \t", "App").name, "App") << "a title with nothing left after cleaning names nothing";
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "", "").name, "");

        WriteManifest(_project.Root(), "Project", "A game about maps");
        const McpAppIdentity identity = ReadMcpAppIdentity(_contentRoots, _programRoots, "Window", "App");
        EXPECT_EQ(identity.name, "Project");
        EXPECT_EQ(identity.projectName, "Project");
        EXPECT_EQ(identity.projectDescription, "A game about maps");
    }

    TEST_F(McpAppIdentityTest, AProjectsTextIsOneBoundedLineWithoutQuotes) {
        // The character references are how an attribute holds a line break; the 47 ASCII bytes leave no room for the two-byte character
        const String longName = Format(" say &quot;x\\&quot;&#10;now&#x2028;{}", String(60, 'a'));
        WriteManifest(_project.Root(), longName, Format("first&#10;second {}", String(300, 'b')));

        const McpAppIdentity identity = ReadMcpAppIdentity(_contentRoots, _programRoots, "", "");
        EXPECT_EQ(identity.name, Format("say xnow{}", String(kMaxMcpAppNameBytes - 8, 'a')));
        EXPECT_EQ(identity.projectDescription.substr(0, 13), "first second ");
        EXPECT_EQ(identity.projectDescription.size(), kMaxMcpAppDescriptionBytes);

        const String beforeTheCut(kMaxMcpAppNameBytes - 1, 'a');
        WriteManifest(_project.Root(), Format("{}\xC3\xA9tail", beforeTheCut));
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "", "").name, beforeTheCut);
    }

    TEST_F(McpAppIdentityTest, TheVersionIsTheProgramsAndNeverAProjects) {
        WriteFile(_project.Root() / "changelog/version.txt", "9.9.9\n");
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "", "").version, "");

        WriteFile(_app.Root() / "changelog/version.txt", "1.4.2\n");
        EXPECT_EQ(ReadMcpAppIdentity(_contentRoots, _programRoots, "", "").version, "1.4.2");
    }

}  // namespace BECore::Tests

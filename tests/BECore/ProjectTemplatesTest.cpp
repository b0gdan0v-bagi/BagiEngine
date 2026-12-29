#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/FileSystem/ProjectTemplates.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScenes = "<SceneManager/>\n";
        constexpr StringView kScript = "return {}\n";

        class ProjectTemplatesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _base = TestTempDirectory("BagiProjectTemplatesTest");
                MakeEmptyDirectory(_base);
                _templates = _base / "templates";
                _game = _templates / "game";
                WriteFile(_game / "project.xml", "<project name=\"A game\" startScene=\"Menu\" description=\"What it is\"/>\n");
                WriteFile(_game / "config" / "SceneConfig.xml", kScenes);
                WriteFile(_game / "assets" / "scripts" / "game.luau", kScript);
                _target = _base / "made";
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            static bool Exists(const Path& path) {
                return GetFileInfo(path.View()).has_value();
            }

            /// Whether @p folder has no entry at all
            static bool IsEmptyFolder(const Path& folder) {
                bool empty = true;
                EXPECT_TRUE(WalkDirectory(folder.View(), WalkMode::Folder, [&empty](StringView, FileKind) {
                                empty = false;
                                return false;
                            }).has_value());
                return empty;
            }

            Path _base;
            Path _templates;
            Path _game;
            Path _target;
        };

    }  // namespace

    TEST_F(ProjectTemplatesTest, TheListHoldsTheProjectFoldersByTheirIds) {
        WriteFile(_templates / "another" / "project.xml", "<project name=\"Another\" startScene=\"Main\"/>\n");
        WriteFile(_templates / "notes" / "readme.txt", "no manifest");
        WriteFile(_templates / "stray.txt", "no folder");

        const Vector<ProjectTemplate> found = ListProjectTemplates(_templates);

        ASSERT_EQ(found.size(), 2u);
        EXPECT_EQ(found[0].id, "another"_intern);
        EXPECT_EQ(found[0].description, "");
        EXPECT_EQ(found[1].id, "game"_intern);
        EXPECT_EQ(found[1].name, "A game");
        EXPECT_EQ(found[1].description, "What it is");
        EXPECT_EQ(found[1].folder.View(), _game.View());
        EXPECT_TRUE(ListProjectTemplates(_base / "none").empty());
    }

    TEST_F(ProjectTemplatesTest, AProjectIsACopyWithAManifestOfItsOwn) {
        WriteFile(_game / ".DS_Store", "noise");
        WriteFile(_game / ".bagi-backup" / "old.xml", "noise");
        MakeDirectory(_target);
        const Array<Path, 2> targets{_target, _base / "deeper" / "new"};

        for (const Path& target : targets) {
            const auto made = CreateProjectFromTemplate(_game, target, "My \"own\" game");

            ASSERT_TRUE(made.has_value()) << made.error().c_str();
            EXPECT_EQ(ReadFile(target / "config" / "SceneConfig.xml"), kScenes);
            EXPECT_EQ(ReadFile(target / "assets" / "scripts" / "game.luau"), kScript);
            EXPECT_FALSE(Exists(target / ".DS_Store"));
            EXPECT_FALSE(Exists(target / ".bagi-backup"));
            const auto manifest = ReadProjectManifest(target);
            ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
            EXPECT_EQ(manifest->_name, "My \"own\" game");
            EXPECT_EQ(manifest->_startScene, "Menu"_intern);
            EXPECT_EQ(manifest->_engineVersion, String(kEngineVersion));
            EXPECT_EQ(manifest->_contentVersion, Optional<uint32_t>(kContentVersion));
            EXPECT_EQ(manifest->_description, "");
        }
    }

    TEST_F(ProjectTemplatesTest, AProjectHoldsTheAgentFilesBeforeItsManifestAndKeepsTheTemplatesOwn) {
        WriteFile(_game / "opencode.json", "{\"mine\": true}\n");
        WriteFile(_game / "AGENTS.md", "mine\n");

        const auto made = CreateProjectFromTemplate(_game, _target, "Game");

        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        EXPECT_EQ(ReadFile(_target / ".mcp.json"), kClaudeMcpJson);
        EXPECT_EQ(ReadFile(_target / ".gemini" / "settings.json"), kGeminiSettingsJson);
        EXPECT_EQ(ReadFile(_target / "opencode.json"), "{\"mine\": true}\n");
        EXPECT_EQ(ReadFile(_target / "AGENTS.md"), "mine\n");
        EXPECT_EQ(ReadFile(_target / "CLAUDE.md"), kProjectClaudeMd);
    }

    TEST_F(ProjectTemplatesTest, ARefusalWritesNothing) {
        for (const StringView name : {StringView(""), StringView("   "), StringView("two\nlines"), StringView("two\xC2\x85lines")}) {
            EXPECT_FALSE(CreateProjectFromTemplate(_game, _target, name).has_value());
            EXPECT_FALSE(Exists(_target));
        }
        EXPECT_FALSE(CreateProjectFromTemplate(_templates / "none", _target, "Game").has_value());
        EXPECT_FALSE(Exists(_target));
        EXPECT_FALSE(CreateProjectFromTemplate(_game, Path(), "Game").has_value());

        const Path notes = _target / "notes.txt";
        WriteFile(notes, "mine");
        for (const Path& taken : {_target, notes}) {
            const auto made = CreateProjectFromTemplate(_game, taken, "Game");

            ASSERT_FALSE(made.has_value());
            EXPECT_NE(made.error().find("not an empty folder"), String::npos) << made.error().c_str();
        }
        EXPECT_EQ(ReadFile(notes), "mine");
        EXPECT_FALSE(Exists(_target / "project.xml"));
    }

    TEST_F(ProjectTemplatesTest, AFailedCopyLeavesNoHalfProject) {
        // A link that leads nowhere is listed and cannot be copied
        CreateSymlink(_game / "assets" / "gone.png", _base / "nothing");

        EXPECT_FALSE(CreateProjectFromTemplate(_game, _target, "Game").has_value());
        EXPECT_FALSE(Exists(_target));
        EXPECT_FALSE(Exists(_target / ".mcp.json"));

        MakeDirectory(_target);
        EXPECT_FALSE(CreateProjectFromTemplate(_game, _target, "Game").has_value());
        EXPECT_TRUE(IsEmptyFolder(_target));
    }

}  // namespace BECore::Tests

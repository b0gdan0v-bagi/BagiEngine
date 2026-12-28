// The uses of a string key over content roots of their own: what a rename rewrites, what it only lists, and that a rewrite
// moves no other byte.

#include <BECore/Config/ConfigManager.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/StringTable/StringReferences.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kNode =
            "<?xml version=\"1.0\"?>\r\n<!-- a HUD -->\r\n<node name='Hud'>\r\n  <components>\r\n    <component type=\"Label\"  text=\"{#hud.title}: {{#hud.title} {score}\"/>\r\n"
            "  </components>\r\n</node>\r\n";
        constexpr StringView kScreen = "<ui>\n    <text id=\"Title\" text=\"{#hud.title}\" />\n</ui>\n";
        constexpr StringView kHtml = "<div>\n  <span>{#hud.title} {#hud.other}</span>\n</div>\n";
        constexpr StringView kScene = "<SceneManager><scene name=\"Main\" caption=\"{#hud.title}\"/></SceneManager>\n";
        constexpr StringView kTutorial = "<Tutorials><step id=\"a\" text=\"hud.title\"/></Tutorials>\n";

        /// @p text with every `{#from}` that starts no `{{` written as `{#to}`, by hand: what the cases expect
        String Renamed(StringView text, StringView from, StringView to) {
            const String old = Format("{{#{}}}", from);
            const String fresh = Format("{{#{}}}", to);
            String result{text};
            for (size_t at = result.find(old); at != String::npos; at = result.find(old, at + 1)) {
                if (at == 0 || result[at - 1] != '{') {
                    result.replace(at, old.size(), fresh);
                }
            }
            return result;
        }

        class StringReferencesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeEmptyDirectory(_root);
                WriteFile(Engine("config/nodes/EngineHud.xml"), kNode);
                WriteFile(Game("config/nodes/Hud.xml"), kNode);
                WriteFile(Game("config/SceneConfig.xml"), kScene);
                WriteFile(Game("config/Tutorial.xml"), kTutorial);
                WriteFile(Game("config/UIStrings.xml"), "<UIStrings><language id=\"en\"><string key=\"hud.title\" text=\"{#hud.title}\"/></language></UIStrings>");
                WriteFile(Game("assets/ui/hud.ui.xml"), kScreen);
                WriteFile(Game("assets/ui/hud.ui.html"), kHtml);
            }

            void TearDown() override {
                RemoveDirectory(_root);
            }

            [[nodiscard]] Path Engine(StringView file) const {
                return _root / "engine" / file;
            }

            [[nodiscard]] Path Game(StringView file) const {
                return _root / "game" / file;
            }

            void Mount() {
                _files.AddContentRoot(_root / "engine");
                _files.AddContentRoot(_root / "game");
                _files.Initialize();
                _configs.Initialize();
            }

            Vector<StringUse> Rename(const Vector<StringTableDocument::Rename>& renames, StringView held = {}) {
                return RenameStringReferences(_files, _configs, renames, [held](StringView path) { return path == held; });
            }

            static const StringUse* Use(const Vector<StringUse>& uses, StringView path, StringUseMark mark) {
                for (const StringUse& use : uses) {
                    if (StringView{use.path} == path && use.mark == mark) {
                        return &use;
                    }
                }
                return nullptr;
            }

            Path _root = TestTempDirectory("string_references");
            FileSystem _files;
            ConfigManager _configs{_files};
        };

        TEST_F(StringReferencesTest, ListsEveryFileThatNamesTheKeyWithItsMark) {
            Mount();

            const Vector<StringUse> uses = FindStringUses(_files, "hud.title");

            EXPECT_NE(Use(uses, "config/nodes/Hud.xml", StringUseMark::Rewritten), nullptr);
            EXPECT_NE(Use(uses, "assets/ui/hud.ui.xml", StringUseMark::Rewritten), nullptr);
            EXPECT_NE(Use(uses, "assets/ui/hud.ui.html", StringUseMark::Rewritten), nullptr);
            EXPECT_NE(Use(uses, "config/SceneConfig.xml", StringUseMark::Listed), nullptr);
            EXPECT_NE(Use(uses, "config/nodes/EngineHud.xml", StringUseMark::Listed), nullptr);
            EXPECT_NE(Use(uses, "config/Tutorial.xml", StringUseMark::BareValue), nullptr);
            EXPECT_EQ(uses.size(), 6u);  // the table itself is no use of a key
        }

        TEST_F(StringReferencesTest, ARenameChangesTheReferenceAndNoOtherByte) {
            Mount();
            const ChangeRecorder changes;

            const Vector<StringUse> uses = Rename({{"hud.title", "hud.caption"}});

            EXPECT_EQ(ReadFile(Game("config/nodes/Hud.xml")), Renamed(kNode, "hud.title", "hud.caption"));
            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.xml")), Renamed(kScreen, "hud.title", "hud.caption"));
            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.html")), Renamed(kHtml, "hud.title", "hud.caption"));
            EXPECT_EQ(ReadFile(Game("config/SceneConfig.xml")), kScene);
            EXPECT_EQ(ReadFile(Engine("config/nodes/EngineHud.xml")), kNode);
            EXPECT_EQ(ReadFile(Game("config/Tutorial.xml")), kTutorial);
            EXPECT_EQ(uses.size(), 6u);
            // The node file is a loaded config, so the manager takes the new text and tells who listens
            EXPECT_EQ(changes.names, (Vector<PoolString>{"Hud"_intern}));
            const auto cached = _configs.GetConfig("Hud"_intern).GetChild("components").GetChild("component").GetAttribute("text");
            ASSERT_TRUE(cached.has_value());
            EXPECT_EQ(*cached, "{#hud.caption}: {{#hud.title} {score}");
        }

        TEST_F(StringReferencesTest, AScriptsReferenceIsListedAndARenameNeverWritesTheScript) {
            // Markup in a string must not make the script pass for a node file
            constexpr StringView kScript = "local xml = \"<node>\"\nlabel.text = \"{#hud.title}\"\nlocal tail = \"</node>\"\n";
            WriteFile(Game("assets/hud.luau"), kScript);
            Mount();

            EXPECT_NE(Use(FindStringUses(_files, "hud.title"), "assets/hud.luau", StringUseMark::Listed), nullptr);
            const Vector<StringUse> uses = Rename({{"hud.title", "hud.caption"}});

            EXPECT_NE(Use(uses, "assets/hud.luau", StringUseMark::Listed), nullptr);
            EXPECT_EQ(ReadFile(Game("assets/hud.luau")), kScript);
        }

        TEST_F(StringReferencesTest, TwoKeysThatSwapNamesSwapTheirReferences) {
            Mount();

            const Vector<StringUse> uses = Rename({{"hud.title", "hud.other"}, {"hud.other", "hud.title"}});

            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.html")), "<div>\n  <span>{#hud.other} {#hud.title}</span>\n</div>\n");
            EXPECT_FALSE(uses.empty());
        }

        TEST_F(StringReferencesTest, AHeldFileAndAFailedWriteAreListedWithTheReason) {
            Mount();
            // The temporary file of the atomic write cannot be made where a folder is
            MakeDirectory(Path(Format("{}{}", Game("assets/ui/hud.ui.xml").View(), kAtomicTempSuffix)));

            const Vector<StringUse> uses = Rename({{"hud.title", "hud.caption"}}, "assets/ui/hud.ui.html");

            for (const StringView path : {"assets/ui/hud.ui.xml", "assets/ui/hud.ui.html"}) {
                const StringUse* use = Use(uses, path, StringUseMark::Listed);
                ASSERT_NE(use, nullptr) << String{path}.c_str();
                EXPECT_FALSE(use->problem.empty()) << String{path}.c_str();
            }
            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.html")), kHtml);
            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.xml")), kScreen);
            EXPECT_NE(Use(uses, "config/nodes/Hud.xml", StringUseMark::Rewritten), nullptr);
        }

        TEST_F(StringReferencesTest, WithAContentOverlayTheRewriteGoesThere) {
            ASSERT_TRUE(_files.SetContentOverlay(_root / "overlay").has_value());
            Mount();

            static_cast<void>(Rename({{"hud.title", "hud.caption"}}));

            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.xml")), kScreen);
            EXPECT_EQ(ReadFile(_root / "overlay" / "assets/ui/hud.ui.xml"), Renamed(kScreen, "hud.title", "hud.caption"));
            EXPECT_EQ(ReadFile(_root / "overlay" / "config/nodes/Hud.xml"), Renamed(kNode, "hud.title", "hud.caption"));
            // The copy of the overlay is the one a later rename finds and may rewrite again
            const Vector<StringUse> uses = FindStringUses(_files, "hud.caption");
            EXPECT_NE(Use(uses, "assets/ui/hud.ui.xml", StringUseMark::Rewritten), nullptr);
        }

        TEST_F(StringReferencesTest, ARenameKeepsTheParameterOfAReference) {
            WriteFile(Game("assets/ui/hud.ui.xml"), "<ui>\n    <text text=\"{#hud.title|score} {#hud.title}\" />\n</ui>\n");
            Mount();

            static_cast<void>(Rename({{"hud.title", "hud.caption"}}));

            EXPECT_EQ(ReadFile(Game("assets/ui/hud.ui.xml")), "<ui>\n    <text text=\"{#hud.caption|score} {#hud.caption}\" />\n</ui>\n");
        }

    }  // namespace

}  // namespace BECore::Tests

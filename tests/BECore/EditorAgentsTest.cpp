#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/ToastRecorder.h>
#include <Widgets/McpConnect/EditorAgents.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFileName = "list.xml";

        String Listed(const Vector<EditorAgent>& agents) {
            String keys;
            for (const EditorAgent& agent : agents) {
                keys += Format("{}={} ", agent.key.ToStringView(), agent.label);
            }
            return keys;
        }

        String Wrapped(StringView entries) {
            return Format("<root>{}</root>", entries);
        }

        /// A list of a good entry `good` around @p entry, parsed; the good one has to stay whatever @p entry is
        Vector<String> ProblemsOf(StringView entry) {
            Vector<String> problems;
            const String text = Wrapped(Format(R"(<agent key="good" label="Good" program="good"/>{})", entry));
            const Vector<EditorAgent> agents = ParseEditorAgents(text, kFileName, problems);
            EXPECT_EQ(Listed(agents), "good=Good ") << entry.data();
            return problems;
        }

        void WriteList(const Path& root, StringView key) {
            MakeEmptyDirectory(root / "config");
            WriteFile(root / "config" / kEditorAgentsFileName, Wrapped(Format(R"(<agent key="{}" label="{}" program="{}"/>)", key, key, key)));
        }

    }  // namespace

    class EditorAgentsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            EditorAgentCatalog::DestroyInstance();
        }

        void TearDown() override {
            EditorAgentCatalog::DestroyInstance();
        }

        TestTempFolder _folder{"EditorAgents"};
    };

    TEST_F(EditorAgentsTest, TheShippedListHasTheFourAgentsInOrderAndNoProblem) {
        LogRecorder log;
        ToastRecorder toasts;
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.Refresh(Path());
        LogEvent::Flush();

        EXPECT_EQ(Listed(catalog.GetAgents()), "claude=Claude opencode=OpenCode gemini=Gemini codex=Codex ");
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorAgents"}), 0u);
        EXPECT_TRUE(toasts.recorded.empty());

        const EditorAgent* openCode = catalog.Find("opencode");
        ASSERT_NE(openCode, nullptr);
        ASSERT_TRUE(openCode->setup.has_value());
        EXPECT_EQ(openCode->setup->label, "OpenCode");
        ASSERT_EQ(openCode->setup->parts.size(), 2u);
        // The file blocks of Copy setup are the ones a new project gets
        const EditorAgent* gemini = catalog.Find("gemini");
        ASSERT_TRUE(gemini != nullptr && gemini->setup && gemini->setup->parts.size() == 1u);
        EXPECT_TRUE(StringView(openCode->setup->parts.back().text).ends_with(kOpenCodeJson));
        EXPECT_TRUE(StringView(gemini->setup->parts.back().text).ends_with(kGeminiSettingsJson));
    }

    TEST_F(EditorAgentsTest, ABadEntryIsDroppedAloneAndNamed) {
        struct Case {
            StringView entry;
            StringView named;  ///< what the message has to hold
        };
        constexpr Case kCases[] = {
            {R"(<agent label="A" program="a"/>)", "entry 2: has no key"},
            {R"(<agent key="Upper" label="A" program="a"/>)", "agent 'Upper'"},
            {R"(<agent key="a b" label="A" program="a"/>)", "agent 'a b'"},
            {R"(<agent key="abcdefghijklmnopqrstuvwxyz0123456" label="A" program="a"/>)", "a key is 1 to 32"},
            {R"(<agent key="shell" label="A" program="a"/>)", "agent 'shell'"},
            {R"(<agent key="good" label="Twice" program="a"/>)", "agent 'good'"},
            {R"(<agent key="x" program="a"/>)", "label"},
            {R"(<agent key="x" label="" program="a"/>)", "label"},
            {R"(<agent key="x" label="one&#10;two" program="a"/>)", "label"},
            {R"(<agent key="x" label="abcdefghijklmnopqrstuvwxyz0123456" program="a"/>)", "label"},
            {R"(<agent key="x" label="A"/>)", "program"},
            {R"(<agent key="x" label="A" program="bin/a"/>)", "program"},
            {R"(<agent key="x" label="A" program="-a"/>)", "program"},
            {R"(<agent key="x" label="A" program="a b"/>)", "program"},
            {R"(<agent key="x" label="A" program="a" extra="1"/>)", "unknown attribute 'extra'"},
            {R"(<agent key="x" label="A" program="a"><other/></agent>)", "unknown child <other>"},
            {R"(<agent key="x" label="A" program="a">words</agent>)", "takes no text"},
            {R"(<agent key="x" label="A" program="a"><arg/></agent>)", "needs a value"},
            {R"(<agent key="x" label="A" program="a"><arg value="a&#9;b"/></agent>)", "needs a value"},
            {R"(<agent key="x" label="A" program="a"><arg value="1" other="2"/></agent>)", "unknown attribute 'other'"},
            {R"(<agent key="x" label="A" program="a"><arg value="1">2</arg></agent>)", "takes no child"},
            {R"(<agent key="x" label="A" program="a"><arg value="1" ifHelp=""/></agent>)", "ifHelp"},
            {R"(<agent key="x" label="A" program="a"><arg value="1" ifHelp="a b"/></agent>)", "ifHelp"},
            {R"(<agent key="x" label="A" program="a"><arg value="1" ifHelp="a"/><arg value="2" ifHelp="b"/></agent>)", "two different ifHelp"},
            {R"(<agent key="x" label="A" program="a"><setup/><setup/></agent>)", "two <setup>"},
            {R"(<agent key="x" label="A" program="a"><setup label=""/></agent>)", "label"},
            {R"(<agent key="x" label="A" program="a"><setup><run/></setup></agent>)", "unknown child <run>"},
            {R"(<agent key="x" label="A" program="a"><setup><command/></setup></agent>)", "<command> is one line"},
            {R"(<agent key="x" label="A" program="a"><setup><command>a&#10;b</command></setup></agent>)", "<command> is one line"},
            {R"(<agent key="x" label="A" program="a"><setup><comment>a&#13;b</comment></setup></agent>)", "<comment>"},
            {R"(<agent key="x" label="A" program="a"><setup><comment><b/></comment></setup></agent>)", "unknown child <b>"},
            {R"(<tool key="x"/>)", "entry 2: <tool> is not <agent>"},
        };
        for (const Case& bad : kCases) {
            const Vector<String> problems = ProblemsOf(bad.entry);
            ASSERT_EQ(problems.size(), 1u) << bad.entry.data();
            EXPECT_TRUE(StringView(problems[0]).starts_with(kFileName)) << problems[0].c_str();
            EXPECT_NE(StringView(problems[0]).find(bad.named), StringView::npos) << problems[0].c_str();
        }
    }

    TEST_F(EditorAgentsTest, TheGuidesExampleIsAGoodListThatAddsAnAgent) {
        Vector<String> problems;
        const Path example = Path(__FILE__).Parent() / "GuideEditorAgentsExample.xml";
        Vector<EditorAgent> user = ParseEditorAgents(ReadFile(example), kFileName, problems);
        Vector<EditorAgent> shipped = ParseEditorAgents(ReadFile(ShippedEditorAgentsFile(CoreManager::GetFileSystem())), kFileName, problems);
        EXPECT_TRUE(problems.empty()) << (problems.empty() ? "" : problems.front().c_str());
        EXPECT_EQ(Listed(MergeEditorAgents(std::move(shipped), std::move(user))), "claude=Claude opencode=OpenCode gemini=Gemini codex=Codex my-agent=My agent ");
    }

    TEST_F(EditorAgentsTest, ATextThatIsNoListIsOneMessage) {
        for (const StringView text : {StringView(""), StringView("<root><agent></root>"), StringView(R"(<agents><agent key="x" label="A" program="a"/></agents>)")}) {
            Vector<String> problems;
            EXPECT_TRUE(ParseEditorAgents(text, kFileName, problems).empty()) << text.data();
            EXPECT_EQ(problems.size(), 1u) << text.data();
        }
    }

    TEST_F(EditorAgentsTest, TheUsersFileReplacesByKeyInPlaceAndAppendsNewKeys) {
        const Path user = _folder.Root() / kEditorAgentsFileName;
        // The second entry is bad, so the shipped one of its key stays
        WriteFile(user, Wrapped(R"(<agent key="mine" label="Mine" program="mine"/>
                                   <agent key="gemini" label="Broken" program="no/path"/>
                                   <agent key="opencode" label="Other" program="opencode2"/>)"));
        ToastRecorder toasts;
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.Refresh(user);

        EXPECT_EQ(Listed(catalog.GetAgents()), "claude=Claude opencode=Other gemini=Gemini codex=Codex mine=Mine ");
        const EditorAgent* replaced = catalog.Find("opencode");
        ASSERT_NE(replaced, nullptr);
        EXPECT_TRUE(replaced->arguments.empty());
        EXPECT_FALSE(replaced->setup.has_value());
        ASSERT_EQ(toasts.Count(ToastLevel::Warning), 1u);
        const String toast = toasts.Texts(ToastLevel::Warning).front();
        EXPECT_NE(StringView(toast).find(user.View()), StringView::npos) << toast.c_str();
        EXPECT_NE(StringView(toast).find("agent 'gemini'"), StringView::npos) << toast.c_str();
    }

    TEST_F(EditorAgentsTest, ABrokenUsersFileLeavesTheShippedList) {
        const Path user = _folder.Root() / kEditorAgentsFileName;
        WriteFile(user, "<root><agent key=");
        ToastRecorder toasts;
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.Refresh(user);

        EXPECT_EQ(Listed(catalog.GetAgents()), "claude=Claude opencode=OpenCode gemini=Gemini codex=Codex ");
        EXPECT_EQ(toasts.Count(ToastLevel::Warning), 1u);
    }

    TEST_F(EditorAgentsTest, TheListIsParsedAgainOnlyWhenAFileChanged) {
        const Path user = _folder.Root() / kEditorAgentsFileName;
        ToastRecorder toasts;
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.Refresh(user);
        const uint32_t without = catalog.GetVersion();
        EXPECT_TRUE(toasts.recorded.empty()) << "a missing file is not a problem";

        WriteFile(user, Wrapped(R"(<agent key="bad" label="Bad"/>)"));
        catalog.Refresh(user);
        const uint32_t bad = catalog.GetVersion();
        catalog.Refresh(user);
        EXPECT_NE(bad, without);
        EXPECT_EQ(catalog.GetVersion(), bad);
        EXPECT_EQ(toasts.recorded.size(), 1u);

        WriteFile(user, Wrapped(R"(<agent key="mine" label="Mine" program="mine"/>)"));
        catalog.Refresh(user);
        EXPECT_NE(catalog.GetVersion(), bad);
        EXPECT_NE(catalog.Find("mine"), nullptr);

        catalog.Refresh(Path());
        EXPECT_EQ(catalog.Find("mine"), nullptr);
    }

    TEST_F(EditorAgentsTest, TheAddressAndTheHintAreSubstitutedOnce) {
        EXPECT_EQ(ExpandEditorAgentText("${url}/x ${hint}${url}", "http://here", StringView("say ${url} and ${hint}")), "http://here/x say ${url} and ${hint}http://here");
        constexpr StringView kKept = "${token} ${BAGI_MCP_URL} $url ${url ${hint} $";
        EXPECT_EQ(ExpandEditorAgentText(kKept, "u"), kKept);
        EXPECT_EQ(ExpandEditorAgentText("$${url}", "u", StringView("h")), "$u");
    }

    /// The list names the programs the editor starts, so no layer above the engine may have a say
    TEST_F(EditorAgentsTest, OnlyTheEnginesListIsReadNeverAnAppsOrAProjectsOne) {
        const Path engine = _folder.Root() / "engine";
        const Path app = _folder.Root() / "app";
        const Path project = _folder.Root() / "project";
        WriteList(engine, "engine");
        WriteList(app, "app");
        WriteList(project, "project");
        FileSystem files;
        files.AddContentRoot(engine);
        files.AddContentRoot(app);
        ASSERT_TRUE(files.SetProjectFolder(project).has_value());

        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.SetShippedFile(ShippedEditorAgentsFile(files));
        catalog.Refresh(Path());
        EXPECT_EQ(Listed(catalog.GetAgents()), "engine=engine ");

        // A config layer above the engine's, as an app's is: what a lookup by virtual path would answer with
        catalog.SetShippedFile(std::nullopt);
        const Vector<Path> layers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::config);
        ASSERT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::config, app / "config"));
        catalog.Refresh(Path());
        CoreManager::GetFileSystem().Unmount(MountPoints::config);
        for (const Path& layer : layers) {
            CoreManager::GetFileSystem().Mount(MountPoints::config, layer);
        }
        EXPECT_EQ(Listed(catalog.GetAgents()), "claude=Claude opencode=OpenCode gemini=Gemini codex=Codex ");
    }

}  // namespace BECore::Tests

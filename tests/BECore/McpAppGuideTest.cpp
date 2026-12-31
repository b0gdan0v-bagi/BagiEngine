// The program's own guide of the editor's MCP server: where its file is looked for, what rejects it and how it is served beside the engine's.

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Mcp/McpAppCard.h>
#include <BECore/Mcp/McpAppGuide.h>
#include <BECore/Mcp/McpProtocol.h>
#include <BECore/Mcp/McpTable.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kEngineTable = R"({"server":"t","instructions":"i","scriptGuide":"s","tools":[],"guide":{"scenes":"# Scenes\n"},"hints":{}})";

        constexpr StringView kTopic = R"({"topic":"maps","summary":"The maps of the app","text":"# The maps of the app\n"})";
        constexpr StringView kRecipe = R"({"topic":"maps","recipe":"open-a-map","title":"Open a map","keywords":["open","map","tilegrid"],"text":"## Open a map\nText.\n"})";

        String GuideOf(StringView topics, StringView recipes) {
            return Format(R"({{"format":1,"topics":[{}],"recipes":[{}]}})", topics, recipes);
        }

        String Replaced(StringView text, StringView what, StringView with) {
            String out(text);
            const size_t at = out.find(String(what));
            EXPECT_NE(at, String::npos) << String(what).c_str();
            if (at != String::npos) {
                out.replace(at, what.size(), with.data(), with.size());
            }
            return out;
        }

        class McpAppGuideTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                auto table = McpTable::Parse(kEngineTable);
                ASSERT_TRUE(table.has_value()) << table.error().c_str();
                _engineTable = std::move(*table);
            }

            /// The error of the parse of @p json, empty when it is taken
            String ErrorOf(StringView json) {
                const auto guide = ParseMcpAppGuide(json, *_engineTable);
                return guide ? String() : guide.error();
            }

            /// The table of the committed engine assets with @p guide as the app's file
            IntrusivePtr<McpTable> TableWith(StringView guide) {
                WriteFile(_app.Root() / kMcpAppGuideFile, guide);
                FileSystem fileSystem;
                fileSystem.AddContentRoot(Path(BagiContentRoots::kEngine));
                fileSystem.AddContentRoot(_app.Root());
                fileSystem.Initialize();
                auto table = McpTable::LoadEngine(fileSystem);
                EXPECT_TRUE(table.has_value()) << table.error().c_str();
                return table ? std::move(*table) : IntrusivePtr<McpTable>();
            }

            /// The text of the answer of the call of the tool @p name over @p table, with no editor behind it
            static String Call(const IntrusivePtr<McpTable>& table, StringView name, StringView arguments) {
                ControlService service;
                const IntrusivePtr<ControlClient> client = service.OpenLocalClient("mcp");
                Optional<String> response;
                HandleMcpMessage(table, Format(R"({{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{{"name":"{}","arguments":{}}}}})", name, arguments), service, client,
                                 [&response](Optional<String> answer) { response = std::move(answer); });
                service.Drain();
                if (!response) {
                    ADD_FAILURE() << "no answer";
                    return {};
                }
                const ControlReply reply(*response);
                for (const JsonView item : MemberOf(reply.Result(), "content").Items()) {
                    return StringOf(item, "text");
                }
                return {};
            }

            IntrusivePtr<McpTable> _engineTable;
            TestTempFolder _app{"McpGuideApp"};
        };

    }  // namespace

    TEST_F(McpAppGuideTest, TheFileIsThatOfTheProgramsOwnRootAndOfNothingElse) {
        const TestTempFolder engine("McpGuideEngine");
        const TestTempFolder package("McpGuidePackage");
        const TestTempFolder project("McpGuideProject");
        const TestTempFolder overlay("McpGuideOverlay");
        for (const TestTempFolder* folder : {&engine, &package, &project, &overlay}) {
            WriteFile(folder->Root() / kMcpAppGuideFile, "{}");
        }
        // A package made from a project keeps the project, manifest and all, in a root of its own
        WriteFile(package.Root() / "project.xml", R"(<project name="P" startScene="main"/>)");
        MakeDirectory(_app.Root() / "assets");

        const auto find = [&](bool appBelowTheOthers) {
            FileSystem fileSystem;
            fileSystem.AddContentRoot(engine.Root());
            if (appBelowTheOthers) {
                fileSystem.AddContentRoot(_app.Root());
            }
            fileSystem.AddContentRoot(package.Root());
            EXPECT_TRUE(fileSystem.SetProjectFolder(project.Root()).has_value());
            EXPECT_TRUE(fileSystem.SetContentOverlay(overlay.Root()).has_value());
            fileSystem.Initialize();
            return FindMcpAppGuide(fileSystem);
        };

        EXPECT_TRUE(find(false).Empty());
        EXPECT_TRUE(find(true).Empty());
        WriteFile(_app.Root() / kMcpAppGuideFile, "{}");
        EXPECT_EQ(String(find(true).View()), String((_app.Root() / kMcpAppGuideFile).View()));
        EXPECT_TRUE(find(false).Empty());
    }

    TEST_F(McpAppGuideTest, OfSeveralRootsOfTheProgramTheHighestIsRead) {
        const TestTempFolder engine("McpGuideEngine");
        const TestTempFolder upper("McpGuideUpper");
        WriteFile(_app.Root() / kMcpAppGuideFile, "{}");
        WriteFile(upper.Root() / kMcpAppGuideFile, "{}");
        FileSystem fileSystem;
        fileSystem.AddContentRoot(engine.Root());
        fileSystem.AddContentRoot(_app.Root());
        fileSystem.AddContentRoot(upper.Root());
        fileSystem.Initialize();

        EXPECT_EQ(String(FindMcpAppGuide(fileSystem).View()), String((upper.Root() / kMcpAppGuideFile).View()));
    }

    TEST_F(McpAppGuideTest, AFileThatKeepsEveryBoundIsTaken) {
        const auto guide = ParseMcpAppGuide(GuideOf(kTopic, kRecipe), *_engineTable);
        ASSERT_TRUE(guide.has_value()) << guide.error().c_str();
        ASSERT_EQ(guide->topics.size(), 1u);
        EXPECT_EQ(guide->topics[0].summary, "The maps of the app");
        ASSERT_EQ(guide->recipes.size(), 1u);
        EXPECT_EQ(guide->recipes[0].keywords.size(), 3u);
    }

    TEST_F(McpAppGuideTest, AFileThatIsWrongInAPartIsRefusedWithThatPart) {
        const auto topicWith = [](StringView what, StringView with) { return GuideOf(Replaced(kTopic, what, with), kRecipe); };
        const auto recipeWith = [](StringView what, StringView with) { return GuideOf(kTopic, Replaced(kRecipe, what, with)); };
        const auto fileWith = [](StringView what, StringView with) { return Replaced(GuideOf(kTopic, kRecipe), what, with); };
        const String twoRecipes = Format("{},{}", kRecipe, kRecipe);
        const String twoTopics = Format("{},{}", kTopic, kTopic);
        String manyTopics(kTopic);
        for (size_t index = 0; index < kMaxMcpAppTopics; ++index) {
            manyTopics.append(Format(",{}", Replaced(kTopic, "maps", Format("maps{}", index))));
        }

        struct Case {
            String json;
            const char* says;
        };
        const Case cases[] = {
            {"{", "no JSON"},
            {"[]", "the file is no object"},
            {fileWith(R"("format":1,)", R"("format":1,"tools":[],)"), "unknown key 'tools'"},
            {fileWith(R"("format":1,)", R"("format":1,"hints":{},)"), "unknown key 'hints'"},
            {fileWith(R"("format":1,)", R"("format":1,"instructions":"x",)"), "unknown key 'instructions'"},
            {fileWith(R"("format":1,)", R"("format":1,"prompts":[],)"), "unknown key 'prompts'"},
            {fileWith(R"("format":1,)", R"("format":1,"format":1,)"), "'format' twice"},
            {fileWith(R"("format":1)", R"("format":2)"), "'format' is not 1"},
            {R"({"format":1,"topics":[]})", "no 'recipes'"},
            {GuideOf("", ""), "'topics' is no list"},
            {GuideOf(manyTopics, kRecipe), "'topics' is no list"},
            {topicWith(R"("maps")", R"("Maps")"), "no name of"},
            {topicWith(R"("maps")", R"("scenes")"), "has a topic 'scenes' already"},
            {topicWith(R"("maps")", R"("app")"), "has a topic 'app' already"},
            {GuideOf(twoTopics, kRecipe), "is there twice"},
            {topicWith(R"("The maps of the app")", Format(R"("{}")", String(kMaxMcpAppSummaryBytes + 1, 'a'))), "summary is no string"},
            {topicWith(R"("# The maps of the app\n")", Format(R"("{}")", String(kMaxMcpAppTopicBytes + 1, 'a'))), "text is no string"},
            {topicWith(R"("summary")", R"("title")"), "unknown key 'title'"},
            {recipeWith(R"("maps")", R"("other")"), "is no topic of the file"},
            {GuideOf(Format("{},{}", kTopic, Replaced(kTopic, "maps", "walls")), kRecipe), "'walls' has no recipe"},
            {recipeWith(R"("open-a-map")", R"("-2")"), "recipe is no name"},
            {GuideOf(kTopic, twoRecipes), "the recipe is there twice"},
            {recipeWith(R"(["open","map","tilegrid"])", R"(["open","map"])"), "keywords is no list"},
            {recipeWith(R"(["open","map","tilegrid"])", R"(["a","b","c","d","e","f","g","h","i"])"), "keywords is no list"},
            {recipeWith(R"(["open","map","tilegrid"])", R"(["open","map",3])"), "keywords holds"},
            {recipeWith(R"("## Open a map\nText.\n")", Format(R"("{}")", String(kMaxMcpAppRecipeBytes + 1, 'a'))), "text is no string"},
            {recipeWith(R"("title":"Open a map")", R"("title":"")"), "title is no string"},
            {recipeWith(R"("title")", R"("hint":"x","title")"), "unknown key 'hint'"},
        };
        for (const Case& wrong : cases) {
            EXPECT_NE(ErrorOf(wrong.json).find(wrong.says), String::npos) << wrong.says << " got: " << ErrorOf(wrong.json).c_str();
        }
    }

    TEST_F(McpAppGuideTest, AFileOverItsBoundIsNotRead) {
        const String file = String((_app.Root() / "app.json").View());
        WriteFile(Path(StringView(file)), Format("{}{}", GuideOf(kTopic, kRecipe), String(kMaxMcpAppGuideBytes, ' ')));
        EXPECT_FALSE(ReadMcpAppGuide(Path(StringView(file)), *_engineTable).has_value());
    }

    TEST_F(McpAppGuideTest, GuideAndHowtoServeTheAppsTopicsBesideTheEngines) {
        const IntrusivePtr<McpTable> table = TableWith(GuideOf(kTopic, kRecipe));
        ASSERT_TRUE(table);
        EXPECT_EQ(table->GetAppGuideError(), "");
        EXPECT_EQ(table->GetTopics().back(), "maps");

        EXPECT_EQ(Call(table, "guide", R"({"topic":"maps"})"), "# The maps of the app\n");
        EXPECT_EQ(Call(table, "guide", R"({"topic":"maps","recipe":"Open a map"})"), "## Open a map\nText.\n");
        EXPECT_NE(Call(table, "guide", R"({"topic":"nothing"})").find(", maps, app"), String::npos);
        EXPECT_NE(Call(table, "howto", R"({"query":"tilegrid"})").find(R"(guide(topic=\"maps\", recipe=\"open-a-map\"))"), String::npos);

        const String card = Call(table, "guide", R"({"topic":"app"})");
        EXPECT_NE(card.find(R"("guide":[{"topic":"maps","summary":"The maps of the app"}])"), String::npos) << card.c_str();
    }

    TEST_F(McpAppGuideTest, AnEnginesRecipeWinsATieOfHowto) {
        // The engine's guide has a recipe titled with the word too, and no recipe scores more for one word than its title does
        const String recipe = Replaced(Replaced(kRecipe, R"("Open a map")", R"("Topics")"), R"("open","map","tilegrid")", R"("topics","list","guide")");
        const IntrusivePtr<McpTable> table = TableWith(GuideOf(kTopic, recipe));
        ASSERT_TRUE(table);

        const ControlReply answer(Call(table, "howto", R"({"query":"topics"})"));
        Vector<String> topics;
        for (const JsonView hit : MemberOf(answer.View(), "hits").Items()) {
            topics.push_back(StringOf(hit, "topic"));
        }
        ASSERT_FALSE(topics.empty());
        EXPECT_NE(topics.front(), "maps");
    }

    TEST_F(McpAppGuideTest, ABrokenFileLeavesTheEnginesTableAndTheCardSaysWhy) {
        const IntrusivePtr<McpTable> table = TableWith(R"({"format":1,"tools":[]})");
        ASSERT_TRUE(table);

        EXPECT_TRUE(table->GetAppTopics().empty());
        EXPECT_NE(table->FindTopic("start"), nullptr);
        EXPECT_NE(table->GetAppGuideError().find("unknown key 'tools'"), String::npos) << table->GetAppGuideError().c_str();
        const String card = Call(table, "guide", R"({"topic":"app"})");
        EXPECT_NE(card.find(R"("guideError":"assets/mcp/app.json: )"), String::npos) << card.c_str();
    }

    TEST_F(McpAppGuideTest, TheCommittedGuideOfBagiDemoJoinsTheCommittedTable) {
        FileSystem fileSystem;
        fileSystem.AddContentRoot(Path(BagiContentRoots::kEngine));
        fileSystem.AddContentRoot(Path(BagiContentRoots::kEngine) / "tools/demo");
        fileSystem.Initialize();

        const auto table = McpTable::LoadEngine(fileSystem);
        ASSERT_TRUE(table.has_value()) << table.error().c_str();
        EXPECT_EQ((*table)->GetAppGuideError(), "");
        EXPECT_FALSE((*table)->GetAppTopics().empty());
    }

}  // namespace BECore::Tests

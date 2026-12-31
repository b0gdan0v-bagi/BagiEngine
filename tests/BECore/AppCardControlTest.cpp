#include <Apps/AppEditorTools.h>
#include <Apps/IApp.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectNotes.h>
#include <BECore/TestAppDocument.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeEditorPanel.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/AppCardControl.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ToolGame : public IApp {
        public:
            PoolString GetName() const override {
                return "Card Game"_intern;
            }

            PoolString GetSceneName() const override {
                return PoolString();
            }

            void RegisterEditorTools(AppEditorTools& tools) override {
                AppToolPanel panel;
                panel.id = "state";
                panel.title = "State";
                panel.draw = [] {};
                tools.AddPanel(std::move(panel));
            }
        };

        /// The content of an app that carries the engine under its own root, so the engine's files are below both roots
        class AppCardControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _dir = TestTempDirectory("app_card");
                MakeEmptyDirectory(_dir);
                WriteAsset(_dir / "engine", "EnginePanel");
                WriteAsset(_dir, "ProgramPanel");
                WriteAsset(_dir, "NumberPanel");
                _fileSystem.AddContentRoot(_dir / "engine");
                _fileSystem.AddContentRoot(_dir);
                _fileSystem.Initialize();
                _configs.Initialize();
                RegisterAppCardControl(_service, _configs, _fileSystem, [this] { return _tools; });
            }

            void TearDown() override {
                UnregisterAppCardControl(_service);
                _handles.clear();
                AppDocuments::DestroyInstance();
                RemoveDirectory(_dir);
            }

            static void WriteAsset(const Path& root, StringView name) {
                MakeDirectory(root / "config" / "panels");
                WriteFile(root / "config" / "panels" / Format("{}.xml", name), StringView(Format(R"(<PanelAsset id="{}" title="{}"/>)", name, name)));
            }

            void List(StringView asset, StringView id, StringView command = {}) {
                PanelCatalogEntry entry;
                entry.id = PoolString::Intern(id);
                entry.label = String(id);
                entry.command = String(command);
                entry.asset = String(asset);
                entry.panel = &_panel;
                _handles.push_back(PanelCatalog::GetInstance().Register(std::move(entry)));
            }

            static TestAppDocument& AddDocument(StringView kind) {
                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>(PoolString::Intern(kind));
                TestAppDocument& added = *document;
                EXPECT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
                return added;
            }

            ControlReply Card() {
                return CallControlText(_service, 1, "app_card");
            }

            static Vector<String> TextsOf(JsonView array, StringView member) {
                Vector<String> texts;
                for (const JsonView item : array.Items()) {
                    texts.push_back(StringOf(item, member));
                }
                return texts;
            }

            static Vector<String> Strings(JsonView array) {
                Vector<String> texts;
                for (const JsonView item : array.Items()) {
                    String text;
                    item.ReadText(text);
                    texts.push_back(std::move(text));
                }
                return texts;
            }

            static size_t CountOf(JsonView array) {
                size_t count = 0;
                for ([[maybe_unused]] const JsonView item : array.Items()) {
                    ++count;
                }
                return count;
            }

            Path _dir;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            ControlService _service;
            const AppEditorTools* _tools = nullptr;
            FakeEditorPanel _panel;
            Vector<PanelCatalogHandle> _handles;
        };

    }  // namespace

    TEST_F(AppCardControlTest, AProgramWithNothingOfItsOwnAnswersEmptyLists) {
        List("EnginePanel", "Engine");

        const ControlReply reply = Card();

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(CountOf(MemberOf(reply.Result(), "documents")), 0u);
        EXPECT_EQ(CountOf(MemberOf(reply.Result(), "panels")), 0u) << "the engine's panel says nothing about the program";
        EXPECT_FALSE(MemberOf(reply.Result(), "truncated").IsValid());
    }

    TEST_F(AppCardControlTest, ProjectNotesAreSaidToBeThereAndNotTold) {
        WriteFile(_dir / "project" / "project.xml", R"(<project name="K" startScene="main"/>)");
        ASSERT_TRUE(_fileSystem.SetProjectFolder(_dir / "project").has_value());
        EXPECT_FALSE(MemberOf(Card().Result(), "notes").IsValid());

        WriteFile(_dir / "project" / kProjectNotesFile, "## Secret title\nsecret text\n");
        const ControlReply reply = Card();

        EXPECT_EQ(BoolOf(reply.Result(), "notes"), Optional<bool>(true));
        EXPECT_EQ(StringView(reply.Text()).find("ecret"), StringView::npos) << reply.Text().data();
    }

    TEST_F(AppCardControlTest, ADocumentKindListsItsNamesItsOpenDocumentAndItsPanels) {
        TestAppDocument& document = AddDocument("number");
        document.files[String("first")] = 1;
        document.files[String("second")] = 2;
        document.panels.push_back("NumberPanel");
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(document, "second").has_value());
        List("NumberPanel", "Number");
        List("ProgramPanel", "Program", "view.program");

        const ControlReply reply = Card();

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        const JsonView kind = *MemberOf(reply.Result(), "documents").Items().begin();
        EXPECT_EQ(StringOf(kind, "kind"), "number");
        EXPECT_EQ(StringOf(kind, "title"), "Test Number");
        EXPECT_EQ(StringOf(kind, "current"), "second");
        EXPECT_EQ(CountOf(MemberOf(kind, "names")), 2u);
        EXPECT_EQ(Strings(MemberOf(kind, "panels")), (Vector<String>{"NumberPanel"}));
        const JsonView panels = MemberOf(reply.Result(), "panels");
        EXPECT_EQ(TextsOf(panels, "id"), (Vector<String>{"Program"})) << "the panel of the document is under its kind alone";
        EXPECT_EQ(TextsOf(panels, "command"), (Vector<String>{"view.program"}));
    }

    TEST_F(AppCardControlTest, TheDebugPanelsOfThePlayingAppAreTheProgramsToo) {
        AppEditorTools tools;
        ToolGame game;
        tools.Activate(game, _service);
        _tools = &tools;

        const ControlReply reply = Card();

        const JsonView panels = MemberOf(reply.Result(), "panels");
        EXPECT_EQ(TextsOf(panels, "id"), (Vector<String>{"state"})) << reply.Text().data();
        EXPECT_EQ(TextsOf(panels, "title"), (Vector<String>{"State"}));
        EXPECT_EQ(TextsOf(panels, "command"), (Vector<String>{"card_game.view.state"}));
        tools.Clear();
    }

    TEST_F(AppCardControlTest, EveryListIsBoundedAndSaysItWasCut) {
        for (size_t i = 0; i <= kMaxCardKinds; ++i) {
            AddDocument(StringView(Format("kind{}", i)));
        }
        TestAppDocument& first = *static_cast<TestAppDocument*>(AppDocuments::GetInstance().GetDocuments()[0].Get());
        for (size_t i = 0; i < kMaxCardNames + 5; ++i) {
            first.files[Format("name{}", i)] = 0;
        }
        for (size_t i = 0; i <= kMaxCardPanels; ++i) {
            List("ProgramPanel", StringView(Format("Panel{}", i)));
        }

        const ControlReply reply = Card();

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        const JsonView documents = MemberOf(reply.Result(), "documents");
        EXPECT_EQ(CountOf(documents), kMaxCardKinds);
        const JsonView kind = *documents.Items().begin();
        EXPECT_EQ(CountOf(MemberOf(kind, "names")), kMaxCardNames);
        EXPECT_EQ(NumberOf(kind, "total"), static_cast<double>(kMaxCardNames + 5));
        EXPECT_EQ(CountOf(MemberOf(reply.Result(), "panels")), kMaxCardPanels);
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), true);
    }

    TEST_F(AppCardControlTest, ALongNameIsCutBetweenCharacters) {
        String name(kMaxCardTextBytes - 1, 'n');
        const String kept = name;
        name += "\xC3\xA9tail";
        AddDocument("number").files[name] = 0;

        const ControlReply reply = Card();

        const JsonView kind = *MemberOf(reply.Result(), "documents").Items().begin();
        EXPECT_EQ(Strings(MemberOf(kind, "names")), (Vector<String>{kept})) << reply.Text().data();
    }

}  // namespace BECore::Tests

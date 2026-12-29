// The model of the String Table panel over a content root and a running table of its own: what reaches the table and when,
// what Save writes and refuses, and what a change from elsewhere does.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/StringTable/StringTablePanelModel.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFile = R"(<UIStrings default="en">
  <!-- the menu -->
  <language id="en">
    <string key="menu.start" text="Start" />
    <string key="menu.quit" text="Quit" />
  </language>
  <language id="ru">
    <string key="menu.start" text="Начать" />
  </language>
</UIStrings>
)";
        constexpr StringView kScreen = "<ui><text text=\"{#menu.start}\"/></ui>\n";
        constexpr size_t kEn = 0;
        constexpr size_t kRu = 1;
        constexpr int kSteadyFrames = 10;

        struct Toasts : SubscriptionHolder {
            Toasts() {
                Subscribe<EditorToastEvent, &Toasts::OnToast>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }

            Vector<String> texts;
        };

        struct Highlights : SubscriptionHolder {
            Highlights() {
                Subscribe<ViewportTextFitHighlightEvent, &Highlights::OnHighlight>(this);
            }

            void OnHighlight(const ViewportTextFitHighlightEvent& event) {
                sent.push_back(event.enabled);
            }

            Vector<bool> sent;
        };

        class StringTablePanelModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeEmptyDirectory(_root);
                MakeDirectory(_root / "config");
                MakeDirectory(_root / "assets");
            }

            void TearDown() override {
                _model = {};
                RemoveDirectory(_root);
            }

            [[nodiscard]] Path TableFile() const {
                return _root / "config" / "UIStrings.xml";
            }

            /// Mounts the root as it is now, loads the running table as a game does and makes the model
            void Start() {
                _files.AddContentRoot(_root);
                _files.Initialize();
                _configs.Initialize();
                if (_configs.HasConfig("UIStrings"_intern)) {
                    _table.LoadFromXml(_configs.GetConfig("UIStrings"_intern));
                }
                _model = New<StringTablePanelModel>();
                _model->SetServices(_configs, _files, _table);
                _model->Initialize();
                _model->Update();
            }

            void StartWithFile(StringView text = kFile) {
                WriteFile(TableFile(), text);
                Start();
            }

            StringTablePanelView& View() {
                return _model->GetView();
            }

            size_t Row(StringView key) {
                return Require(_model->GetDocument().FindRow(key));
            }

            void Type(StringView key, size_t language, StringView text) {
                _model->SetText(Row(key), language, text);
                _model->Update();
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            }

            void RunWithName(PoolString command, StringView name) {
                View().keyInput = String{name};
                Run(command);
            }

            /// The string the running table has for @p key in @p language, "<none>" when it has none
            String Running(StringView language, StringView key) {
                const PoolString before = _table.GetLanguage();
                const PoolString defaulted = _table.GetDefaultLanguage();
                const PoolString id = PoolString::Intern(language);
                // Find() falls back to the default language, which would hide a missing string
                _table.SetDefaultLanguage(id);
                _table.SetLanguage(id);
                const Optional<StringView> found = _table.Find(key);
                const String text = found ? String{*found} : String{"<none>"};
                _table.SetDefaultLanguage(defaulted);
                _table.SetLanguage(before);
                return text;
            }

            Vector<String> ShownKeys() {
                _model->Update();
                Vector<String> keys;
                for (const StringTableShownRow& shown : _model->GetShownRows()) {
                    keys.emplace_back(_model->GetDocument().GetKey(shown.row));
                }
                return keys;
            }

            static const EditorDocumentState* FindDocument(const Vector<EditorDocumentState>& documents, StringView id) {
                for (const EditorDocumentState& document : documents) {
                    if (StringView{document.id} == id) {
                        return &document;
                    }
                }
                return nullptr;
            }

            Path _root = TestTempDirectory("string_table_panel");
            FileSystem _files;
            ConfigManager _configs{_files};
            UIStrings _table;
            IntrusivePtr<StringTablePanelModel> _model;
        };

        TEST_F(StringTablePanelModelTest, AGameWithoutAStringTableGivesAnEmptyViewAndNoError) {
            const LogRecorder log;

            Start();
            _model->OnOpenChanged(true);
            RunWithName(EditorCommandIds::kStringTableAddKey, "menu.new");
            LogEvent::Flush();

            EXPECT_FALSE(View().loaded);
            EXPECT_FALSE(View().message.empty());
            EXPECT_TRUE(ShownKeys().empty());
            EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        }

        TEST_F(StringTablePanelModelTest, AFileThatDoesNotParseGivesItsError) {
            StartWithFile("<UIStrings><language id=\"en\">");

            EXPECT_FALSE(View().loaded);
            EXPECT_NE(View().message.find("config/UIStrings.xml:"), String::npos) << View().message.c_str();
        }

        TEST_F(StringTablePanelModelTest, AnEditIsInTheRunningTableBeforeSaveAndNotInTheFile) {
            StartWithFile();

            Type("menu.start", kEn, "Play");
            Type("menu.quit", kRu, "Выход");
            RunWithName(EditorCommandIds::kStringTableAddKey, "menu.help");
            Type("menu.help", kEn, "Help");

            EXPECT_EQ(Running("en", "menu.start"), "Play");
            EXPECT_EQ(Running("ru", "menu.quit"), "Выход");
            EXPECT_EQ(Running("en", "menu.help"), "Help");
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(ReadFile(TableFile()), kFile);
            const Vector<EditorDocumentState> documents = CoreManager::GetEditorDocuments().Collect();
            const EditorDocumentState* document = FindDocument(documents, "config:UIStrings");
            ASSERT_NE(document, nullptr);
            EXPECT_EQ(document->path, "config/UIStrings.xml");
        }

        TEST_F(StringTablePanelModelTest, ACellCommittedAgainIsListedOnceForTheRunningTable) {
            StartWithFile();
            const size_t listed = _model->GetTableStrings().size();

            Type("menu.start", kEn, "Play");
            Type("menu.start", kEn, "Go");
            // The only cell the file did not have
            Type("menu.quit", kRu, "Выход");
            Type("menu.quit", kRu, "Уйти");

            EXPECT_EQ(_model->GetTableStrings().size(), listed + 1);
        }

        TEST_F(StringTablePanelModelTest, ARenameOrADeletionOfAKeyReachesTheTableAtSave) {
            WriteFile(_root / "assets" / "menu.ui.xml", kScreen);
            StartWithFile();

            Run(EditorCommandIds::kStringTableSelect, "menu.start");
            ASSERT_EQ(View().references.size(), 1u);
            EXPECT_EQ(View().references[0].path, "assets/menu.ui.xml");
            RunWithName(EditorCommandIds::kStringTableRenameKey, "menu.play");
            Run(EditorCommandIds::kStringTableSelect, "menu.quit");
            Run(EditorCommandIds::kStringTableDeleteKey);

            EXPECT_EQ(Running("en", "menu.start"), "Start");
            EXPECT_EQ(Running("en", "menu.play"), "<none>");
            EXPECT_EQ(Running("en", "menu.quit"), "Quit");

            Run(EditorCommandIds::kStringTableSave);

            EXPECT_EQ(Running("en", "menu.start"), "<none>");
            EXPECT_EQ(Running("en", "menu.play"), "Start");
            EXPECT_EQ(Running("ru", "menu.play"), "Начать");
            EXPECT_EQ(Running("en", "menu.quit"), "<none>");
            EXPECT_EQ(ReadFile(_root / "assets" / "menu.ui.xml"), "<ui><text text=\"{#menu.play}\"/></ui>\n");
            EXPECT_NE(ReadFile(TableFile()).find("key=\"menu.play\" text=\"Start\""), String::npos);
            EXPECT_EQ(ReadFile(TableFile()).find("menu.quit"), String::npos);
            EXPECT_FALSE(View().dirty);
            EXPECT_FALSE(View().changedOnDisk);
            EXPECT_TRUE(View().leftPlaces.empty());
            EXPECT_EQ(FindDocument(CoreManager::GetEditorDocuments().Collect(), "config:UIStrings"), nullptr);
        }

        TEST_F(StringTablePanelModelTest, SaveLeavesAFileWithUnsavedEditsAndListsIt) {
            WriteFile(_root / "assets" / "menu.ui.xml", kScreen);
            StartWithFile();
            const EditorDocumentsHandle open = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& out) {
                EditorDocumentState screen;
                screen.id = "uiDocument:assets/menu.ui.xml";
                screen.dirty = true;
                screen.path = "assets/menu.ui.xml";
                out.push_back(eastl::move(screen));
            });

            Run(EditorCommandIds::kStringTableSelect, "menu.start");
            RunWithName(EditorCommandIds::kStringTableRenameKey, "menu.play");
            Run(EditorCommandIds::kStringTableSave);

            EXPECT_EQ(ReadFile(_root / "assets" / "menu.ui.xml"), kScreen);
            ASSERT_EQ(View().leftPlaces.size(), 1u);
            EXPECT_EQ(View().leftPlaces[0].path, "assets/menu.ui.xml");
            EXPECT_EQ(View().leftPlaces[0].key, "menu.start");
        }

        TEST_F(StringTablePanelModelTest, RevertGivesTheTableTheFileAgain) {
            StartWithFile();
            Type("menu.start", kEn, "Play");
            Type("menu.quit", kRu, "Выход");
            RunWithName(EditorCommandIds::kStringTableAddKey, "menu.help");
            Run(EditorCommandIds::kStringTableSelect, "menu.start");
            RunWithName(EditorCommandIds::kStringTableRenameKey, "menu.play");

            Run(EditorCommandIds::kStringTableRevert);

            EXPECT_EQ(Running("en", "menu.start"), "Start");
            EXPECT_EQ(Running("ru", "menu.quit"), "<none>");
            EXPECT_EQ(Running("en", "menu.help"), "<none>");
            EXPECT_FALSE(View().dirty);
            EXPECT_EQ(View().selectedKey, "menu.start");
            EXPECT_EQ(ReadFile(TableFile()), kFile);
        }

        TEST_F(StringTablePanelModelTest, AnAddedKeyThatIsRenamedOrDeletedLeavesNothingInTheTable) {
            StartWithFile();

            RunWithName(EditorCommandIds::kStringTableAddKey, "menu.help");
            Type("menu.help", kEn, "Help");
            RunWithName(EditorCommandIds::kStringTableRenameKey, "menu.about");
            EXPECT_EQ(Running("en", "menu.help"), "<none>");
            EXPECT_EQ(Running("en", "menu.about"), "Help");

            Run(EditorCommandIds::kStringTableDeleteKey);
            EXPECT_EQ(Running("en", "menu.about"), "<none>");
            EXPECT_FALSE(View().dirty);
        }

        TEST_F(StringTablePanelModelTest, AFileChangedElsewhereDropsTheEditsWithANotice) {
            StartWithFile();
            Type("menu.start", kEn, "Play");
            RunWithName(EditorCommandIds::kStringTableAddKey, "menu.help");

            String other{kFile};
            other.replace(other.find("\"Quit\""), 6, "\"Exit\"");
            WriteFile(TableFile(), other);
            ASSERT_TRUE(_configs.ReloadConfig("UIStrings"_intern));
            _model->Update();

            EXPECT_TRUE(View().changedOnDisk);
            EXPECT_FALSE(View().dirty);
            EXPECT_EQ(Running("en", "menu.start"), "Start");
            EXPECT_EQ(Running("en", "menu.quit"), "Exit");
            EXPECT_EQ(Running("en", "menu.help"), "<none>");
        }

        TEST_F(StringTablePanelModelTest, AFileThatTurnsUnreadableKeepsTheUnsavedEdits) {
            StartWithFile();
            Type("menu.start", kEn, "Play");
            const auto expectKept = [&] {
                _model->Update();
                EXPECT_TRUE(View().loaded);
                EXPECT_TRUE(View().dirty);
                EXPECT_TRUE(View().fileBroken);
                EXPECT_NE(View().message.find("config/UIStrings.xml"), String::npos) << View().message.c_str();
                EXPECT_EQ(Running("en", "menu.start"), "Play");
                const Optional<size_t> row = _model->GetDocument().FindRow("menu.start");
                ASSERT_TRUE(row);
                EXPECT_EQ(_model->GetDocument().GetText(*row, kEn), StringView{"Play"});
            };
            const Toasts toasts;

            const String wrongRoot = "<Strings/>\n";
            WriteFile(TableFile(), wrongRoot);
            ASSERT_TRUE(_configs.ReloadConfig("UIStrings"_intern));
            expectKept();
            Run(EditorCommandIds::kStringTableSave);
            EXPECT_EQ(ReadFile(TableFile()), wrongRoot);

            RemoveFileIfPresent(TableFile());
            _configs.NotifyConfigChanged("UIStrings"_intern);
            expectKept();
            Run(EditorCommandIds::kStringTableSave);
            EXPECT_FALSE(PathExists(TableFile()));
            EXPECT_EQ(toasts.texts.size(), 2u);

            WriteFile(TableFile(), kFile);
            ASSERT_TRUE(_configs.ReloadConfig("UIStrings"_intern));
            _model->Update();
            EXPECT_FALSE(View().fileBroken);
            EXPECT_TRUE(View().message.empty());
            EXPECT_TRUE(View().dirty);
        }

        TEST_F(StringTablePanelModelTest, SaveRefusesToWriteOverAChangeItHasNotRead) {
            StartWithFile();
            Type("menu.start", kEn, "Play");
            String other{kFile};
            other.replace(other.find("the menu"), 8, "THE MENU");
            WriteFile(TableFile(), other);
            const Toasts toasts;

            Run(EditorCommandIds::kStringTableSave);

            EXPECT_EQ(ReadFile(TableFile()), other);
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(toasts.texts.size(), 1u);
        }

        TEST_F(StringTablePanelModelTest, SaveWaitsWhileAnotherEditorHasUnsavedEditsOfTheTable) {
            StartWithFile();
            Type("menu.start", kEn, "Play");
            // Registered after the model, as the Config Editor is: the model's own row of the file would hide it
            EditorDocumentsHandle other = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& out) {
                EditorDocumentState table;
                table.id = "config:UIStrings";
                table.dirty = true;
                table.path = "config/UIStrings.xml";
                out.push_back(eastl::move(table));
            });
            const Toasts toasts;

            Run(EditorCommandIds::kStringTableSave);

            EXPECT_EQ(ReadFile(TableFile()), kFile);
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(toasts.texts.size(), 1u);

            other.Reset();
            Run(EditorCommandIds::kStringTableSave);

            EXPECT_NE(ReadFile(TableFile()).find("text=\"Play\""), String::npos);
        }

        TEST_F(StringTablePanelModelTest, SaveWaitsWhileADocumentOfTheDocApiHasUnsavedEditsOfTheTable) {
            StartWithFile();
            Type("menu.start", kEn, "Play");
            XmlShapeRegistry registry;
            XmlShapeDocumentSource source(_files, registry);
            ContentDocument* const document = source.Open("config/UIStrings.xml").value_or(nullptr);
            ASSERT_NE(document, nullptr);
            ContentAddress address;
            address.path = "languages[0].strings[1].text";
            ASSERT_TRUE(document->Set(address, PropertyValue(std::in_place_type<String>, String("Exit"))).has_value());
            // The model's own dirty row of the file is the first and wins; a save leaves it out while it asks, so this row is what stops the save
            EditorDocumentsHandle documents = CoreManager::GetEditorDocuments().Add([&source](Vector<EditorDocumentState>& out) { source.AppendUnsaved(out); });
            const Toasts toasts;

            Run(EditorCommandIds::kStringTableSave);

            EXPECT_EQ(ReadFile(TableFile()), kFile);
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(toasts.texts.size(), 1u);
        }

        TEST_F(StringTablePanelModelTest, SaveRefusesATextThatCannotBeDrawnAndNamesIt) {
            StartWithFile();
            Type("menu.start", kRu, "\u05D0");
            Type("menu.quit", kEn, "\u4E2D");
            const Toasts toasts;

            Run(EditorCommandIds::kStringTableSave);

            EXPECT_EQ(ReadFile(TableFile()), kFile);
            EXPECT_TRUE(View().dirty);
            ASSERT_EQ(toasts.texts.size(), 1u);
            EXPECT_EQ(toasts.texts[0], "Not saved: ru: the string 'menu.start' holds Hebrew (U+05D0), which needs shaping that the engine does not do (and 1 more)");
        }

        TEST_F(StringTablePanelModelTest, ADeletionOfANamedKeyAsksFirst) {
            WriteFile(_root / "assets" / "menu.ui.xml", kScreen);
            StartWithFile();
            Run(EditorCommandIds::kStringTableSelect, "menu.start");

            Run(EditorCommandIds::kStringTableDeleteKey);
            EXPECT_TRUE(View().confirmDelete);
            Run(EditorCommandIds::kStringTableDeleteCancel);
            Run(EditorCommandIds::kStringTableDeleteConfirm);
            EXPECT_TRUE(_model->GetDocument().FindRow("menu.start")) << "nothing was asked any more";

            Run(EditorCommandIds::kStringTableDeleteKey);
            Run(EditorCommandIds::kStringTableDeleteConfirm);

            EXPECT_FALSE(_model->GetDocument().FindRow("menu.start"));
            EXPECT_FALSE(View().confirmDelete);
        }

        TEST_F(StringTablePanelModelTest, AChosenLanguageIsTheTablesUntilThePanelIsGone) {
            StartWithFile();
            ASSERT_EQ(View().languages, (Vector<String>{"en", "ru"}));
            ASSERT_EQ(View().languageIndex, 0);

            View().languageIndex = 1;
            _model->Update();
            EXPECT_EQ(_table.GetLanguage(), "ru"_intern);

            _table.SetLanguage("en"_intern);
            _model->Update();
            EXPECT_EQ(View().languageIndex, 0);

            View().languageIndex = 1;
            _model->Update();
            _model = {};
            EXPECT_EQ(_table.GetLanguage(), "en"_intern);
        }

        TEST_F(StringTablePanelModelTest, ADyingPanelLeavesTheGamesLanguageAndTakesItsUnsavedStringsBack) {
            StartWithFile();
            View().languageIndex = 1;
            _model->Update();
            Type("menu.start", kEn, "Play");
            _table.Set("de"_intern, "menu.start", "Los");
            _table.SetLanguage("de"_intern);

            _model = {};

            EXPECT_EQ(_table.GetLanguage(), "de"_intern);
            EXPECT_EQ(Running("en", "menu.start"), "Start");
        }

        TEST_F(StringTablePanelModelTest, TheHighlightIsOnOnlyWhileThePanelIsOpenWithTheBoxChecked) {
            StartWithFile();
            const Highlights highlights;
            _model->OnOpenChanged(true);
            View().highlightFit = true;
            _model->Update();
            _model->Update();
            EXPECT_EQ(highlights.sent, (Vector<bool>{true}));

            _model->OnOpenChanged(false);
            _model->Update();
            EXPECT_EQ(highlights.sent, (Vector<bool>{true, false}));

            _model->OnOpenChanged(true);
            _model = {};
            EXPECT_EQ(highlights.sent, (Vector<bool>{true, false, true, false}));
        }

        TEST_F(StringTablePanelModelTest, TheSearchAndTheFiltersChooseTheRows) {
            StartWithFile();
            EXPECT_EQ(ShownKeys(), (Vector<String>{"menu.start", "menu.quit"}));

            View().onlyMissing = true;
            EXPECT_EQ(ShownKeys(), (Vector<String>{"menu.quit"}));
            Type("menu.quit", kRu, "{n}");
            EXPECT_TRUE(ShownKeys().empty());

            View().onlyMissing = false;
            View().onlyDiffering = true;
            EXPECT_EQ(ShownKeys(), (Vector<String>{"menu.quit"}));

            View().onlyDiffering = false;
            View().search = "начать";
            EXPECT_TRUE(ShownKeys().empty()) << "only ASCII letters ignore their case";
            View().search = "START";
            EXPECT_EQ(ShownKeys(), (Vector<String>{"menu.start"}));
        }

        constexpr StringView kPluralFile = R"(<UIStrings default="en">
  <language id="en">
    <string key="points" one="{n} point" other="{n} points" />
    <string key="menu.quit" text="Quit" />
  </language>
  <language id="ru">
    <string key="points" one="{n} очко" other="{n} очка" />
    <string key="menu.quit" text="Выход" />
  </language>
</UIStrings>
)";

        TEST_F(StringTablePanelModelTest, TheRunningTableFollowsAFormEditAndARevert) {
            StartWithFile(kPluralFile);
            ASSERT_TRUE(_table.SetLanguage("ru"_intern));
            UIVars variables;
            variables.Set("n"_intern, 3);
            const auto shown = [&] { return variables.Expand(_table.Resolve("{#points|n}", variables)); };
            EXPECT_EQ(shown(), "3 points") << "ru has no form for 3 yet";

            _model->SetText(Row("points"), kRu, "{n} очка", UIPluralCategory::Few);
            EXPECT_EQ(shown(), "3 очка");

            Run(EditorCommandIds::kStringTableRevert);
            EXPECT_EQ(shown(), "3 points");
        }

        TEST_F(StringTablePanelModelTest, APluralRowIsListedUnderMissingUntilItsFormsAreFilled) {
            StartWithFile(kPluralFile);
            View().onlyMissing = true;
            const auto shownForms = [&] {
                _model->Update();
                Vector<String> rows;
                for (const StringTableShownRow& shown : _model->GetShownRows()) {
                    rows.push_back(Format("{} {}", _model->GetDocument().GetKey(shown.row), shown.form ? UIPlural::GetName(*shown.form) : StringView{"-"}));
                }
                return rows;
            };
            EXPECT_EQ(shownForms(), (Vector<String>{"points one", "points few", "points many", "points other"}));

            _model->SetText(Row("points"), kRu, "{n} очка", UIPluralCategory::Few);
            _model->SetText(Row("points"), kRu, "{n} очков", UIPluralCategory::Many);
            EXPECT_TRUE(shownForms().empty());

            Run(EditorCommandIds::kStringTableSelect, "menu.quit");
            EXPECT_TRUE(View().canMakePlural);
            Run(EditorCommandIds::kStringTableMakePlural);
            EXPECT_FALSE(View().canMakePlural);
            EXPECT_TRUE(View().dirty);
            EXPECT_EQ(shownForms(), (Vector<String>{"menu.quit one", "menu.quit few", "menu.quit many", "menu.quit other"}));
            EXPECT_EQ(Running("ru", "menu.quit"), "Выход") << "the text is the form other now";
        }

        TEST_F(StringTablePanelModelTest, AFormOfAnAddedKeyFollowsItsRenameAndGoesWithItsDeletion) {
            StartWithFile(kPluralFile);
            ASSERT_TRUE(_table.SetLanguage("ru"_intern));
            UIVars variables;
            variables.Set("n"_intern, 3);
            const auto shown = [&](StringView reference) { return variables.Expand(_table.Resolve(reference, variables)); };
            RunWithName(EditorCommandIds::kStringTableAddKey, "menu.coins");
            Run(EditorCommandIds::kStringTableMakePlural);
            _model->SetText(Row("menu.coins"), kRu, "{n} монеты", UIPluralCategory::Few);
            _model->Update();
            ASSERT_EQ(shown("{#menu.coins|n}"), "3 монеты");

            RunWithName(EditorCommandIds::kStringTableRenameKey, "menu.money");

            EXPECT_EQ(shown("{#menu.money|n}"), "3 монеты");
            EXPECT_EQ(shown("{#menu.coins|n}"), "menu.coins") << "a key the table has not shows as itself";

            Run(EditorCommandIds::kStringTableDeleteKey);

            EXPECT_EQ(shown("{#menu.money|n}"), "menu.money");
            EXPECT_EQ(shown("{#menu.coins|n}"), "menu.coins");
        }

        TEST_F(StringTablePanelModelTest, ASettledFrameAllocatesNothing) {
            StartWithFile();
            View().search = "menu";
            Run(EditorCommandIds::kStringTableSelect, "menu.start");
            _model->Update();

            ExpectNoAllocations([&] {
                for (int i = 0; i < kSteadyFrames; ++i) {
                    _model->Update();
                }
            });
        }

    }  // namespace

}  // namespace BECore::Tests

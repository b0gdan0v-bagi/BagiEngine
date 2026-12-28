// BindingsComponent in a scene (BECore/Bindings): where its levels come from, when its events count, what a reload keeps, and the check of a game's files.

#include "BindingsComponentTest.h"

#include <Apps/AppManager.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Bindings/BindingData.h>
#include <BECore/Bindings/BindingSources.h>
#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/BindingsTestTypes.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/InputEvents.h>
#include <Generated/BindingsComponentTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using BindingsData::BndFacts;
    using BindingsData::BndFarComponent;
    using BindingsData::BndSpyComponent;

    namespace {

        // The bindings stand on `Logic`, after a spy that comes first in tree order and does not count, since `Logic` has one of its own. The far components are
        // elsewhere only. `Menu` is a hidden canvas with a hidden element
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Early"><components><component type="BndSpyComponent" tag="early"/></components></node>
    <node name="Logic"><components>
      <component type="BndSpyComponent" tag="own"/>
      <component type="BindingsComponent"/>
    </components></node>
    <node name="Group">
      <components/>
      <children>
        <node name="First"><components><component type="BndFarComponent" tag="first"/></components></node>
      </children>
    </node>
    <node name="Second"><components><component type="BndFarComponent" tag="second"/></components></node>
    <node name="Menu"><components>
      <component type="UICanvasComponent" space="Screen" visible="false">
        <elements><element type="UIElement" name="Hint" visible="false"/></elements>
      </component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes/></scene>
</scenes></SceneManager>)";

        constexpr StringView kContext = R"(<context ui="BindingUi" facts="BndFacts" spy="BndSpyComponent" far="BndFarComponent"/>)";

        constexpr StringView kMenuMachine = R"(<machine id="screen" initial="menu"><states>
            <state id="menu">
              <enter><action call="spy.Note" args="'menu'"/><action call="ui.SetCanvasVisible" args="'Menu', true"/></enter>
              <exit><action call="ui.SetCanvasVisible" args="'Menu', false"/></exit>
              <transitions><transition to="over" on="ActionEvent" when="event.action == 'Next'"/></transitions>
            </state>
            <state id="over">
              <enter><action call="spy.Note" args="'over'"/></enter>
              <transitions><transition to="menu" on="ActionEvent" when="event.action == 'Back'"/></transitions>
            </state>
          </states></machine>)";

        // The exit of `running` sends the event of its own transition, which the machine ignores and counts
        constexpr StringView kToggleMachine = R"(<machine id="tweens" initial="running"><states>
            <state id="running">
              <enter><action call="ui.SetVar" args="'animate', 'true'"/><action call="spy.Note" args="'running'"/></enter>
              <exit><action call="ui.Act" args="'Toggle', ''"/></exit>
              <transitions><transition to="stopped" on="ActionEvent" when="event.action == 'Toggle'"/></transitions>
            </state>
            <state id="stopped">
              <enter><action call="ui.SetVar" args="'animate', 'false'"/><action call="spy.Note" args="'stopped'"/></enter>
              <transitions><transition to="running" on="ActionEvent" when="event.action == 'Toggle'"/></transitions>
            </state>
          </states></machine>)";

        String DocumentText(StringView body, StringView context = kContext) {
            return Format("<Bindings>{}{}</Bindings>", context, body);
        }

        IntrusivePtr<const LinkedBindings> Linked(StringView body, StringView name = "component.xml") {
            XmlDeserializer reader;
            const String text = DocumentText(body);
            EXPECT_TRUE(reader.LoadFromString(text)) << text.c_str();
            const auto linked = ReadBindings(reader, name);
            if (!linked.has_value()) {
                for (const String& problem : linked.error()) {
                    ADD_FAILURE() << problem.c_str();
                }
                return New<LinkedBindings>();
            }
            return *linked;
        }

        void Press(StringView action) {
            InputEvents::ActionEvent::Emit(PoolString::Intern(action));
        }

    }  // namespace

    class BindingsComponentTest : public ::testing::Test {
    public:
        SceneNode& Node(StringView name) {
            Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
            return Require(FindNodeBelow(scene.GetRootNode(), name));
        }

    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(kScenesXml));
            _manager = LoadTestScenes(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            _manager->SetActiveScene("Main"_intern);
            EngineEnvironment::UseSceneManager(_manager);
            _factsSource = GetBindingSources().Register("facts", [this] { return TypedRef::Of(_facts); });
            _audio = CoreManager::GetAudio().GetSettings();
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetUIVars().Clear();
            CoreManager::GetUIWindows().Clear();
            CoreManager::GetUIThemes().Clear();
            CoreManager::GetAudio().ApplySettings(_audio);
            _factsSource.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        template <typename T>
        T& Component(StringView node) {
            return Require(Node(node).GetComponent<T>());
        }

        BindingsComponent& Bindings() {
            return Component<BindingsComponent>("Logic");
        }

        BndSpyComponent& Spy() {
            return Component<BndSpyComponent>("Logic");
        }

        bool MenuShown() {
            return Component<UICanvasComponent>("Menu")._visible;
        }

        bool HintShown() {
            return Require(Component<UICanvasComponent>("Menu").GetRoot().FindByName("Hint"_intern)).style.visible;
        }

        void Update() {
            _manager->UpdateAll();
        }

        /// The current state of the first machine, empty before its start
        String State() {
            const BindingRunner* runner = Bindings().GetRunner();
            return runner != nullptr && !runner->Bindings().machines.empty() ? String(runner->MachineStatus(0).state.ToStringView()) : String();
        }

        BndFacts _facts;
        PanelSourceHandle _factsSource;
        AudioSettings _audio;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(BindingsComponentTest, ALevelIsTheUiObjectASourceOfItsNameOrAComponentOfTheOwnNodeThenOfTheScene) {
        _facts.count = 7;
        Bindings().Use(Linked(R"(<bindings>
            <binding on="ActionEvent" call="spy.Note" args="'own'"/>
            <binding on="ActionEvent" call="far.Note" args="'far'"/>
            <binding on="ActionEvent" call="ui.SetVarInt" args="'count', facts.count"/>
        </bindings>)"));
        Update();

        Press("Any");

        EXPECT_EQ(Spy().Notes(), "own");
        EXPECT_EQ(Component<BndSpyComponent>("Early").Notes(), "");
        EXPECT_EQ(Component<BndFarComponent>("First").notes.size(), 1u);
        EXPECT_TRUE(Component<BndFarComponent>("Second").notes.empty());
        EXPECT_EQ(CoreManager::GetUIVars().Get("count"_intern), "7");

        // What was found elsewhere is used while it is in the tree, and no longer
        Node("Group").RemoveChild(&Node("First"));
        Press("Any");

        EXPECT_EQ(Component<BndFarComponent>("Second").notes.size(), 1u);
    }

    TEST_F(BindingsComponentTest, ALevelNobodyFillsIsOneWarningThatNamesIt) {
        _factsSource.Reset();
        LogRecorder log;
        Bindings().Use(Linked(""));

        Update();
        Update();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"component.xml", "level 'facts' has no object"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"has no object"}), 1u);
    }

    TEST_F(BindingsComponentTest, TheUiObjectShowsAndHidesCanvasesAndElementsSetsVariablesAndSendsActions) {
        Bindings().Use(Linked(R"(<bindings>
            <binding on="ActionEvent" when="event.action == 'Show'" call="ui.SetCanvasVisible" args="'Menu', true"/>
            <binding on="ActionEvent" when="event.action == 'Show'" call="ui.SetElementVisible" args="'Hint', true"/>
            <binding on="ActionEvent" when="event.action == 'Show'" call="ui.SetElementState" args="'Hint', 'hinted', true"/>
            <binding on="ActionEvent" when="event.action == 'Show'" call="ui.SetVar" args="'word', 'shown'"/>
            <binding on="ActionEvent" when="event.action == 'Show'" call="ui.SetVarBool" args="'flag', true"/>
            <binding on="ActionEvent" when="event.action == 'Show'" call="ui.Act" args="'Shown', 'twice'"/>
            <binding on="ActionEvent" when="event.action == 'Shown'" call="spy.Note" args="event.value"/>
            <binding on="ActionEvent" when="event.action == 'Lost'" call="ui.SetCanvasVisible" args="'Nowhere', true"/>
            <binding on="ActionEvent" when="event.action == 'Lost'" call="ui.SetElementVisible" args="'Nothing', true"/>
        </bindings>)"));
        Update();

        Press("Show");

        EXPECT_TRUE(MenuShown());
        EXPECT_TRUE(HintShown());
        EXPECT_TRUE(Require(Component<UICanvasComponent>("Menu").GetRoot().FindByName("Hint"_intern)).IsStateOn("hinted"_intern));
        EXPECT_EQ(CoreManager::GetUIVars().Get("word"_intern), "shown");
        EXPECT_EQ(CoreManager::GetUIVars().Get("flag"_intern), "true");
        EXPECT_EQ(Spy().Notes(), "twice");

        LogRecorder log;
        Press("Lost");
        Press("Lost");
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"no canvas on a node 'Nowhere'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"has an element 'Nothing'"}), 1u);
    }

    TEST_F(BindingsComponentTest, TheUiObjectOpensQueuesAndClosesWindowsAndHearsOfAClose) {
        Bindings().Use(Linked(R"(<bindings>
            <binding on="ActionEvent" when="event.action == 'Open'" call="ui.OpenWindow" args="'shop'"/>
            <binding on="ActionEvent" when="event.action == 'Open'" call="ui.QueueWindow" args="'reward', 'gold'"/>
            <binding on="ActionEvent" when="event.action == 'Close'" call="ui.CloseWindow" args="'shop'"/>
            <binding on="ActionEvent" when="event.action == 'Clear'" call="ui.ClearWindows"/>
            <binding on="UIWindowClosedEvent" call="spy.Note" args="event.window"/>
        </bindings>)"));
        Update();
        const UIWindows& windows = CoreManager::GetUIWindows();

        Press("Open");
        EXPECT_NE(windows.Find("shop"_intern), nullptr);
        EXPECT_EQ(windows.GetTop(), "reward"_intern) << "no pop-up of the queue was open, so it came at once";

        Press("Close");
        EXPECT_EQ(windows.Find("shop"_intern), nullptr);
        EXPECT_EQ(Spy().Notes(), "shop");

        Press("Clear");
        EXPECT_TRUE(windows.GetStack().empty());
        EXPECT_EQ(Spy().Notes(), "shop") << "a clear is told to nobody";
    }

    TEST_F(BindingsComponentTest, TheUiObjectSetsTheLevelsAndTheThemeFromAControlAndReadsThemBack) {
        UIThemes& themes = CoreManager::GetUIThemes();
        themes.Set("light"_intern, "primary", Color{255, 255, 255, 255});
        themes.Set("dark"_intern, "primary", Color{0, 0, 0, 255});
        CoreManager::GetAudio().ApplySettings(AudioSettings{});
        Bindings().Use(Linked(R"(<bindings>
            <binding on="ActionEvent" when="event.action == 'Volume'" call="ui.SetVolume" args="'music', event.value"/>
            <binding on="ActionEvent" when="event.action == 'Volume'" call="ui.SetVarFloat" args="'volume', ui.musicVolume"/>
            <binding on="ActionEvent" when="event.action == 'Mute'" call="ui.SetMuted" args="'sfx', event.value"/>
            <binding on="ActionEvent" when="event.action == 'Theme'" call="ui.SetTheme" args="event.value"/>
            <binding on="ActionEvent" when="ui.theme == 'dark'" call="spy.Note" args="'dark'"/>
            <binding on="ActionEvent" when="ui.sfxMuted" call="spy.Note" args="'muted'"/>
        </bindings>)"));
        Update();

        InputEvents::ActionEvent::Emit("Volume"_intern, "0.25"_intern);
        EXPECT_EQ(CoreManager::GetAudio().GetSettings().LevelOf(AudioBus::Music)._volume, 0.25f);
        EXPECT_EQ(CoreManager::GetUIVars().Get("volume"_intern), "0.25") << "the rule after the setter sees the new level";
        EXPECT_EQ(Spy().Notes(), "");

        InputEvents::ActionEvent::Emit("Mute"_intern, "true"_intern);
        EXPECT_TRUE(CoreManager::GetAudio().GetSettings().LevelOf(AudioBus::Sfx)._muted);
        EXPECT_EQ(Spy().Notes(), "muted");

        InputEvents::ActionEvent::Emit("Theme"_intern, "dark"_intern);
        EXPECT_EQ(themes.GetTheme(), "dark"_intern);
        EXPECT_EQ(Spy().Notes(), "muted dark muted");
    }

    TEST_F(BindingsComponentTest, ALevelOrAThemeThatDoesNotReadChangesNothingAndIsWarnedAboutOnce) {
        CoreManager::GetUIThemes().Set("light"_intern, "primary", Color{255, 255, 255, 255});
        Bindings().Use(Linked(R"(<bindings>
            <binding on="ActionEvent" when="event.action == 'Volume'" call="ui.SetVolume" args="'music', event.value"/>
            <binding on="ActionEvent" when="event.action == 'Mute'" call="ui.SetMuted" args="'music', event.value"/>
            <binding on="ActionEvent" when="event.action == 'Theme'" call="ui.SetTheme" args="event.value"/>
            <binding on="ActionEvent" when="event.action == 'Bus'" call="ui.SetVolume" args="'voice', '0.5'"/>
        </bindings>)"));
        Update();
        const uint64_t revision = CoreManager::GetAudio().GetLevelsRevision();
        LogRecorder log;

        for (int i = 0; i < 2; ++i) {
            InputEvents::ActionEvent::Emit("Volume"_intern, "nan"_intern);
            InputEvents::ActionEvent::Emit("Mute"_intern, "maybe"_intern);
            InputEvents::ActionEvent::Emit("Theme"_intern, "sepia"_intern);
            InputEvents::ActionEvent::Emit("Bus"_intern);
        }
        LogEvent::Flush();

        EXPECT_EQ(CoreManager::GetAudio().GetLevelsRevision(), revision);
        EXPECT_EQ(CoreManager::GetUIThemes().GetTheme(), "light"_intern);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"'nan' is no number"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"'maybe' is neither true nor false"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no theme 'sepia'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no audio level 'voice'"}), 1u);
    }

    TEST_F(BindingsComponentTest, AStateLeftByBackTakesItAndTheNextOneIsNotTaken) {
        Bindings().Use(Linked(R"(<machines><machine id="page" initial="settings"><states>
            <state id="settings">
              <exit><action call="ui.TakeBack"/></exit>
              <transitions><transition to="main" on="BackEvent"/></transitions>
            </state>
            <state id="main"/>
          </states></machine></machines>)"));
        Update();

        EXPECT_TRUE(CoreManager::GetLifecycle().OfferBack());
        EXPECT_EQ(State(), "main");
        EXPECT_FALSE(CoreManager::GetLifecycle().OfferBack());
    }

    TEST_F(BindingsComponentTest, NothingRunsWhileDisabledInAnotherSceneOrEditing) {
        Bindings().Use(Linked(Format(R"(<bindings><binding on="ActionEvent" call="spy.Note" args="'heard'"/></bindings><machines>{}</machines>)", kMenuMachine)));
        const auto quiet = [this] {
            Update();
            Press("Next");
            return Spy().Notes().empty() && State().empty() && !MenuShown();
        };

        Bindings().SetEnabled(false);
        EXPECT_TRUE(quiet()) << "disabled";
        Bindings().SetEnabled(true);
        _manager->SetActiveScene("Other"_intern);
        EXPECT_TRUE(quiet()) << "another scene";
        _manager->SetActiveScene("Main"_intern);
        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_TRUE(quiet()) << "editing";
        CoreManager::GetPlaySession().Reset();

        Update();
        EXPECT_TRUE(MenuShown());
        Press("Next");

        EXPECT_EQ(Spy().Notes(), "menu heard over");
        EXPECT_FALSE(MenuShown());
    }

    TEST_F(BindingsComponentTest, ACallThatRemovesTheComponentEndsItsRunInADelivery) {
        Bindings().Use(Linked(R"(<bindings>
            <binding on="ActionEvent" call="spy.Note" args="'gone'"/>
            <binding on="ActionEvent" call="spy.Note" args="'never'"/>
        </bindings>)"));
        Update();
        Spy().hook = [this](PoolString) { Node("Logic").RemoveComponent("BindingsComponent"_intern); };

        Press("Any");
        Press("Any");
        Update();

        EXPECT_EQ(Spy().Notes(), "gone");
    }

    TEST_F(BindingsComponentTest, AComponentRemovedByItsOwnTransitionRunsNoMoreOfItEvenWhileHeld) {
        Bindings().Use(Linked(R"(<machines><machine id="m" initial="s"><states><state id="s">
            <enter><action call="spy.Note" args="'gone'"/><action call="spy.Note" args="'never'"/></enter>
        </state></states></machine></machines>)"));
        const IntrusivePtr<BindingsComponent> held(&Bindings());
        Spy().hook = [this](PoolString) { Node("Logic").RemoveComponent("BindingsComponent"_intern); };

        LogRecorder log;
        Update();
        Update();
        LogEvent::Flush();

        EXPECT_EQ(Spy().Notes(), "gone");
        EXPECT_EQ(log.Count(LogLevel::Warning, {"component.xml"}), 0u);
    }

    TEST_F(BindingsComponentTest, ACallThatRemovesTheNodeDuringAnUpdateDestroysNothingUnderIt) {
        Bindings().Use(Linked(R"(<machines><machine id="m" initial="s"><states><state id="s">
            <enter><action call="ui.Act" args="'Close', ''"/><action call="far.Note" args="'never'"/></enter>
        </state></states></machine></machines>)"));
        struct Closer : SubscriptionHolder {
            BindingsComponentTest* test = nullptr;

            void Watch() {
                Subscribe<InputEvents::ActionEvent, &Closer::OnAction>(this);
            }
            void OnAction(const InputEvents::ActionEvent&) {
                SceneNode& node = test->Node("Logic");
                node.GetParent()->RemoveChild(&node);
            }
        } closer;
        closer.test = this;
        closer.Watch();

        Update();
        Update();

        EXPECT_TRUE(Component<BndFarComponent>("First").notes.empty());
    }

    TEST_F(BindingsComponentTest, ASteadyUpdateAllocatesNothing) {
        Bindings().Use(Linked(Format(
            R"(<machines>{}<machine id="polled" initial="a"><states><state id="a"><transitions><transition to="a" when="facts.over &amp;&amp; spy.over"/></transitions></state></states></machine></machines>)",
            kMenuMachine)));
        Update();
        Update();

        ExpectNoAllocations([this] { Update(); });
    }

    TEST_F(BindingsComponentTest, TheActiveAppIsTheSourceApp) {
        AppManager& games = AppManager::GetInstance();
        games.Initialize();
        games.SwitchTo("FakePlain"_intern);

        const TypedRef shown = GetBindingSources().Find("app");
        const IApp* active = games.GetActive();
        const bool matches = shown && active != nullptr && shown.type->Name() == active->GetTypeMeta().typeName;
        games.Shutdown();

        EXPECT_TRUE(matches);
        EXPECT_FALSE(GetBindingSources().Contains("app"));
    }

    /// The component reads its document from a config folder of the case
    class BindingsComponentReloadTest : public BindingsComponentTest {
    protected:
        void SetUp() override {
            BindingsComponentTest::SetUp();
            _folder.Write("BndReload.xml", DocumentText(Format("<machines>{}</machines>", kMenuMachine)));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, Path(_folder.PathOf(""))));
            _configs.Initialize();
            Bindings().UseConfigs(_configs);
            Bindings()._document = "BndReload"_intern;
            Bindings().OnPropertyWritten("document");
        }

        void Rewrite(StringView body) {
            _folder.Write("BndReload.xml", DocumentText(body));
            ASSERT_TRUE(_configs.ReloadConfig("BndReload"_intern));
        }

        TestTempFolder _folder{"bindings_reload"};
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
    };

    TEST_F(BindingsComponentReloadTest, AReloadKeepsTheStateOfAMachineThatStillHasItAndABrokenOneKeepsWhatRuns) {
        Update();
        Press("Next");
        ASSERT_EQ(State(), "over");
        ASSERT_EQ(Spy().Notes(), "menu over");

        ASSERT_NO_FATAL_FAILURE(Rewrite(R"(<machines><machine id="screen" initial="menu"><states>
            <state id="menu"><enter><action call="spy.Note" args="'new-menu'"/></enter></state>
            <state id="over">
              <enter><action call="spy.Note" args="'new-over'"/></enter>
              <transitions><transition to="menu" on="ActionEvent" when="event.action == 'Leave'"/></transitions>
            </state>
          </states></machine></machines>)"));
        Update();

        EXPECT_EQ(State(), "over");
        EXPECT_EQ(Spy().Notes(), "menu over") << "no enter action runs again";
        const BindingRunner* runner = Bindings().GetRunner();
        ASSERT_NE(runner, nullptr);
        EXPECT_EQ(runner->MachineStatus(0).transitions, 1u);

        ASSERT_NO_FATAL_FAILURE(Rewrite(R"(<bindings><binding on="ActionEvent" call="spy.Missing"/></bindings>)"));
        Update();
        Press("Leave");

        EXPECT_EQ(State(), "menu");
        EXPECT_EQ(Spy().Notes(), "menu over new-menu");
    }

    TEST_F(BindingsComponentReloadTest, AMachineWhoseStateIsGoneStartsAfresh) {
        Update();
        Press("Next");
        ASSERT_EQ(State(), "over");

        ASSERT_NO_FATAL_FAILURE(Rewrite(R"(<machines><machine id="screen" initial="menu"><states>
            <state id="menu"><enter><action call="spy.Note" args="'new-menu'"/></enter></state>
          </states></machine></machines>)"));
        Update();

        EXPECT_EQ(State(), "menu");
        EXPECT_EQ(Spy().Notes(), "menu over new-menu");
    }

    /// The component reads its document from the program's configs, which the case replaces by those of a folder: a state dump load makes a new component
    class BindingsComponentDumpTest : public BindingsComponentTest {
    protected:
        void SetUp() override {
            BindingsComponentTest::SetUp();
            _folder.Write("BndDump.xml", DocumentText(Format("<machines>{}</machines>", kMenuMachine)));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, Path(_folder.PathOf(""))));
            UniquePtr<ConfigManager> mine = MakeUnique<ConfigManager>(_fileSystem);
            mine->Initialize();
            _configs = mine.get();
            _original = EngineEnvironment::UseConfigManager(std::move(mine));
            Bindings()._document = "BndDump"_intern;
            Bindings().OnPropertyWritten("document");
        }

        void TearDown() override {
            _session.Reset();
            BindingsComponentTest::TearDown();
            if (_configs != nullptr) {
                const UniquePtr<ConfigManager> mine = EngineEnvironment::UseConfigManager(std::move(_original));
            }
        }

        void Rewrite(StringView body) {
            _folder.Write("BndDump.xml", DocumentText(body));
            ASSERT_TRUE(_configs->ReloadConfig("BndDump"_intern));
        }

        /// The dump of the scenes as the text of a file
        String Dump() {
            const auto text = SerializeStateDump(CaptureStateDump("TestApp", *_manager));
            EXPECT_TRUE(text.has_value());
            return text.value_or(String{});
        }

        std::expected<Vector<StateDumpUnsaved>, StateDumpError> TryLoad(const String& text) {
            const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
            if (!dump) {
                return std::unexpected(dump.error());
            }
            return LoadStateDump(*dump, _session);
        }

        void Load(const String& text) {
            const auto loaded = TryLoad(text);
            ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        }

        TestTempFolder _folder{"bindings_dump"};
        FileSystem _fileSystem;
        ConfigManager* _configs = nullptr;
        UniquePtr<ConfigManager> _original;
        PlaySession _session;
    };

    TEST_F(BindingsComponentDumpTest, ADumpTakenWithFewerMachinesLoadsAndEveryMachineRuns) {
        Update();
        Press("Next");
        ASSERT_EQ(State(), "over");
        const String dumped = Dump();

        ASSERT_NO_FATAL_FAILURE(Rewrite(Format(R"(<machines>{}<machine id="added" initial="idle"><states><state id="idle"/></states></machine></machines>)", kMenuMachine)));
        ASSERT_NO_FATAL_FAILURE(Load(dumped));
        // A field with fewer entries than the runner has machines would be written past at the update
        ASSERT_EQ(Bindings().MachineStates().size(), 2u);
        Update();

        EXPECT_EQ(Bindings().MachineStates()[0].state, "over"_intern);
        EXPECT_EQ(Bindings().MachineStates()[1].state, "idle"_intern);
    }

    TEST_F(BindingsComponentDumpTest, ALoadedMachineGoesOnFromItsStateAndRunsNoEnterAction) {
        ASSERT_NO_FATAL_FAILURE(Rewrite(Format("<machines>{}</machines>", kToggleMachine)));
        Update();
        Press("Toggle");
        ASSERT_EQ(State(), "stopped");
        const String dumped = Dump();
        Press("Toggle");
        ASSERT_EQ(CoreManager::GetUIVars().Get("animate"_intern), "true");

        ASSERT_NO_FATAL_FAILURE(Load(dumped));

        EXPECT_EQ(Dump(), dumped);
        Update();
        Update();
        const BindingRunner* runner = Bindings().GetRunner();
        ASSERT_NE(runner, nullptr);
        const BindingMachineStatus loaded = runner->MachineStatus(0);
        EXPECT_EQ(loaded.state, "stopped"_intern);
        EXPECT_EQ(loaded.transitions, 1u);
        EXPECT_EQ(loaded.ignored, 1u);
        EXPECT_EQ(CoreManager::GetUIVars().Get("animate"_intern), "false");
        EXPECT_EQ(Spy().Notes(), "");

        Press("Toggle");

        EXPECT_EQ(State(), "running");
        EXPECT_EQ(Spy().Notes(), "running");
    }

    TEST_F(BindingsComponentDumpTest, ADocumentTheInspectorWritesIsLoaded) {
        Node("Logic").RemoveComponent("BindingsComponent"_intern);
        SceneNode& logic = Node("Logic");
        logic.AddComponent(New<BindingsComponent>());
        BindingsComponent& bindings = Bindings();
        Update();
        ASSERT_EQ(bindings.GetRunner(), nullptr);

        // As the inspector's generic editor writes: a component that does not ask to be told hears nothing
        bindings._document = "BndDump"_intern;
        if (bindings.WantsInspectorWrites()) {
            bindings.OnPropertyWritten({});
        }
        Update();

        EXPECT_NE(bindings.GetRunner(), nullptr);
    }

    // A scene's root node is kept by a load, so its component is the live one and reads the dumped `document` only when it is asked to
    TEST_F(BindingsComponentDumpTest, AComponentThatLetItsDocumentGoSinceTheDumpResumesInIt) {
        Node("Logic").RemoveComponent("BindingsComponent"_intern);
        SceneNode& root = Require(_manager->GetSceneByName("Main"_intern)).GetRootNode();
        root.AddComponent(New<BindingsComponent>());
        BindingsComponent& bindings = Require(root.GetComponent<BindingsComponent>());
        bindings._document = "BndDump"_intern;
        bindings.OnPropertyWritten("document");
        Update();
        Press("Next");
        const String dumped = Dump();
        bindings._document = PoolString{};
        bindings.OnPropertyWritten("document");
        Update();
        ASSERT_EQ(bindings.GetRunner(), nullptr);

        ASSERT_NO_FATAL_FAILURE(Load(dumped));
        Update();

        ASSERT_EQ(bindings.MachineStates().size(), 1u);
        EXPECT_EQ(bindings.MachineStates()[0].state, "over"_intern);
        EXPECT_EQ(Spy().Notes(), "") << "the spy is a new one, and no enter action ran on it";
    }

    TEST_F(BindingsComponentDumpTest, ARunStateThatDoesNotReadRefusesTheDump) {
        Update();
        Press("Next");
        String dumped = Dump();
        const StringView taken = R"(transitions="1")";
        const size_t at = dumped.find(taken.data(), 0, taken.size());
        ASSERT_NE(at, String::npos) << dumped.c_str();
        dumped.replace(at, taken.size(), R"(transitions="x")");
        Press("Back");
        const BindingsComponent* const live = &Bindings();

        EXPECT_FALSE(TryLoad(dumped).has_value());

        EXPECT_EQ(&Bindings(), live);
        EXPECT_EQ(State(), "menu");
        EXPECT_EQ(Spy().Notes(), "menu over menu");
    }

    TEST_F(BindingsComponentDumpTest, AFieldAssignedShorterInCodeIsRebuiltWhenAStateIsEntered) {
        Update();
        Bindings()._machines.clear();

        Press("Next");

        ASSERT_EQ(Bindings().MachineStates().size(), 1u);
        EXPECT_EQ(Bindings().MachineStates()[0].state, "over"_intern);
    }

    class BindingsFilesTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(BindingsFilesTest, TheFolderCheckReadsEveryBindingsDocumentAndNothingElse) {
        const TestTempFolder folder("bindings_check");
        MakeDirectory(Path(folder.PathOf("nested")));
        folder.Write("Good.xml", DocumentText(R"(<bindings><binding on="ActionEvent" call="spy.Note" args="event.action"/></bindings>)"));
        folder.Write("nested/Broken.xml", DocumentText(R"(<bindings><binding on="ActionEvent" call="spy.Missing"/></bindings>)"));
        folder.Write("Unrelated.xml", "<SomethingElse call=\"nothing\"/>");
        folder.Write("notes.txt", "<Bindings");

        const Vector<String> problems = CheckBindingsFolder(Path(folder.PathOf("")));

        ASSERT_EQ(problems.size(), 1u);
        EXPECT_NE(problems[0].find("nested/Broken.xml"), String::npos) << problems[0].c_str();
        EXPECT_NE(problems[0].find("Missing"), String::npos) << problems[0].c_str();

        EXPECT_TRUE(CheckBindingsFolder(Path(BagiContentRoots::kEngine) / "config").empty());
        EXPECT_FALSE(CheckBindingsFolder(Path(folder.PathOf("absent"))).empty());
    }

    TEST_F(BindingsFilesTest, ACookedConfigOfAnotherTypeIsNoBindingsDocument) {
        const TestTempFolder folder("bindings_cooked");
        const auto cook = [&folder](const char* file, const auto& object, StringView type) {
            BinarySerializer writer;
            ASSERT_TRUE(WriteContentStamp(writer, type));
            object.Serialize(writer);
            ASSERT_TRUE(writer.SaveToFile(Path(folder.PathOf(file))));
        };
        BindingsDocument document;
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(DocumentText("")));
        document.Deserialize(reader);
        ASSERT_NO_FATAL_FAILURE(cook("CookedGood.bin", document, "BindingsDocument"));
        ASSERT_NO_FATAL_FAILURE(cook("CookedOther.bin", BndFacts{}, "BndFacts"));
        FileSystem fileSystem;
        ASSERT_TRUE(fileSystem.Mount(MountPoints::config, Path(folder.PathOf(""))));
        ConfigManager configs(fileSystem);
        configs.Initialize();

        LogRecorder log;
        EXPECT_TRUE(LoadBindings(configs, "CookedGood").has_value());
        const auto other = LoadBindings(configs, "CookedOther");
        LogEvent::Flush();

        ASSERT_FALSE(other.has_value());
        EXPECT_NE(At(other.error(), 0).find("holds a 'BndFacts'"), String::npos);
    }

}  // namespace BECore::Tests

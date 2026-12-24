#include <BECore/Animation/TweenManager.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Events/UIWindowEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenes = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="A"/></nodes></scene></scenes></SceneManager>)";

        /// Counts the window events, and writes a variable of its own when the scenes are back, as an app may
        struct Listener : SubscriptionHolder {
            Listener() {
                Subscribe<UIWindowEvents::UIWindowOpenedEvent, &Listener::OnOpened>(this);
                Subscribe<UIWindowEvents::UIWindowClosedEvent, &Listener::OnClosed>(this);
                Subscribe<ScenesRestoredEvent, &Listener::OnRestored>(this);
            }
            void OnOpened(const UIWindowEvents::UIWindowOpenedEvent&) {
                ++windowEvents;
            }
            void OnClosed(const UIWindowEvents::UIWindowClosedEvent&) {
                ++windowEvents;
            }
            void OnRestored() {
                CoreManager::GetUIVars().Set("coins"_intern, 0);
                CoreManager::GetUIVars().Set("late"_intern, "written on the way");
            }
            int32_t windowEvents = 0;
        };

        /// The ids and places of the windows as one text, the serials left out
        String WindowsText() {
            const UIWindows& windows = CoreManager::GetUIWindows();
            String text;
            for (const UIOpenWindow& open : windows.GetStack()) {
                text += Format("{}{} ", open.window.CStr(), open.fromQueue ? "*" : "");
            }
            text += "|";
            for (const UIQueuedWindow& queued : windows.GetQueue()) {
                text += Format(" {}={}", queued.window.CStr(), queued.value.CStr());
            }
            return text;
        }

        const StateDumpUnsaved* FindRow(const StateDump& dump, StringView what) {
            for (const StateDumpUnsaved& row : dump.unsaved) {
                if (StringView{row.what} == what) {
                    return &row;
                }
            }
            return nullptr;
        }

    }  // namespace

    class StateDumpStateTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenes));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _clock = CoreManager::GetTime().GetState();
            Clear();
        }

        void TearDown() override {
            Clear();
            CoreManager::GetTime().SetState(_clock);
            CoreManager::GetPause() = {};
            _session.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        static void Clear() {
            CoreManager::GetUIVars().Clear();
            CoreManager::GetUIWindows().Clear();
            CoreManager::GetTweens().Clear();
        }

        StateDump Capture() {
            return CaptureStateDump("TestApp", *_manager);
        }

        void Load(const StateDump& dump) {
            const auto loaded = LoadStateDump(dump, _session);
            ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        }

        PlaySession _session;
        IntrusivePtr<SceneManager> _manager;
        Time::State _clock;
    };

    TEST_F(StateDumpStateTest, TheClockVariablesAndWindowsComeBackThroughAFile) {
        Time& time = CoreManager::GetTime();
        UIVars& vars = CoreManager::GetUIVars();
        UIWindows& windows = CoreManager::GetUIWindows();
        const Time::State kept{.totalTime = 100.0 / 3.0, .frameCount = 1234, .accumulator = 0.04, .fixedDeltaTime = 0.05, .timeScale = 2.0};
        time.SetState(kept);
        vars.Set("coins"_intern, 120);
        vars.Set("title"_intern, "<a> \"b\"\n\tc ");
        vars.Set("empty"_intern, "");
        windows.Open("shop"_intern);
        windows.Enqueue("reward"_intern, "gold"_intern);
        windows.Enqueue("gift"_intern, "gem"_intern);
        const String windowsKept = WindowsText();
        ASSERT_EQ(windowsKept, String("shop reward* | gift=gem"));

        TestTempFolder folder("state_dump");
        const String path = folder.PathOf("moment.state.xml");
        ASSERT_TRUE(WriteStateDump(path, Capture()).has_value());

        time.SetState({.totalTime = 1.0, .frameCount = 2});
        vars.Set("coins"_intern, 1);
        vars.Set("extra"_intern, 1);
        vars.Remove("empty"_intern);
        windows.Clear();
        windows.Open("menu"_intern);
        const Listener listener;
        const auto read = ReadStateDump(path, "TestApp");
        ASSERT_TRUE(read.has_value()) << read.error().detail.c_str();
        Load(*read);

        const Time::State state = time.GetState();
        EXPECT_EQ(state.totalTime, kept.totalTime);
        EXPECT_EQ(state.frameCount, kept.frameCount);
        EXPECT_EQ(state.accumulator, kept.accumulator);
        EXPECT_EQ(state.fixedDeltaTime, kept.fixedDeltaTime);
        EXPECT_EQ(state.timeScale, kept.timeScale);
        EXPECT_EQ(time.GetDeltaTime(), 0.0f);
        EXPECT_EQ(time.GetFixedStepCount(), 0u);
        // What the clock had left of a step counts towards the next one
        time.Advance(0.02);
        EXPECT_EQ(time.GetFixedStepCount(), 1u);

        EXPECT_EQ(vars.GetSortedNames(), (Vector<PoolString>{"coins"_intern, "empty"_intern, "title"_intern}));
        EXPECT_EQ(String(vars.Get("coins"_intern)), String("120"));
        EXPECT_EQ(String(vars.Get("title"_intern)), String("<a> \"b\"\n\tc "));
        EXPECT_EQ(WindowsText(), windowsKept);
        EXPECT_EQ(listener.windowEvents, 0);
    }

    TEST_F(StateDumpStateTest, ThePauseStaysAsItWasBeforeTheLoad) {
        PlayPause& pause = CoreManager::GetPause();
        const StateDump running = Capture();
        pause.SetPaused(true);
        pause.RequestSteps(3, 0.5);
        Load(running);
        EXPECT_TRUE(pause.IsPaused());
        EXPECT_EQ(pause.GetPendingSteps(), 3u);
        EXPECT_EQ(pause.GetStepSeconds(), 0.5);

        const StateDump paused = Capture();
        pause.SetPaused(false);
        Load(paused);
        EXPECT_FALSE(pause.IsPaused());
    }

    TEST_F(StateDumpStateTest, ARunningTweenIsNamedAsNotSaved) {
        EXPECT_EQ(FindRow(Capture(), "tweens"), nullptr);
        const auto tween = CoreManager::GetTweens().Delay(10.0f);

        const StateDump dump = Capture();
        const StateDumpUnsaved* row = FindRow(dump, "tweens");
        ASSERT_NE(row, nullptr);
        EXPECT_NE(row->why.find(" 1 "), String::npos) << row->why.c_str();
    }

    TEST_F(StateDumpStateTest, APartOfTheRunThatDoesNotReadChangesNothing) {
        CoreManager::GetUIWindows().Open("shop"_intern);
        CoreManager::GetUIVars().Set("coins"_intern, 5);
        const auto text = SerializeStateDump(Capture());
        ASSERT_TRUE(text.has_value());
        CoreManager::GetUIVars().Set("coins"_intern, 7);
        const Time::State before = CoreManager::GetTime().GetState();
        const Listener listener;

        const auto refused = [&](StringView from, StringView to, StringView said) {
            String spoiled = *text;
            const size_t at = spoiled.find(from.data(), 0, from.size());
            ASSERT_NE(at, String::npos) << from.data();
            spoiled.replace(at, from.size(), to.data(), to.size());
            const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(spoiled.data()), spoiled.size()}, "TestApp");
            ASSERT_TRUE(dump.has_value()) << dump.error().detail.c_str();
            const auto loaded = LoadStateDump(*dump, _session);
            ASSERT_FALSE(loaded.has_value()) << "expected: " << said.data();
            EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid);
            EXPECT_NE(loaded.error().detail.find(said.data(), 0, said.size()), String::npos) << loaded.error().detail.c_str();
        };
        // A step this short would run without end, and a NaN is a number to a parser
        refused("fixedDeltaTime=\"", "fixedDeltaTime=\"1e-300\" was=\"", "unknown attribute");
        refused("totalTime=\"", "totalTime=\"nan\" was=\"", "unknown attribute");
        refused("<var ", "<var name=\"coins\" value=\"1\" /><var ", "twice");
        refused("<open ", "<open window=\"shop\" fromQueue=\"false\" /><open ", "open twice");
        refused("window=\"shop\"", "window=\"\"", "names no window");
        refused("<uiVars>", "<uiVars><other />", "something but <var>");

        EXPECT_EQ(String(CoreManager::GetUIVars().Get("coins"_intern)), String("7"));
        EXPECT_EQ(CoreManager::GetTime().GetState().totalTime, before.totalTime);
        EXPECT_EQ(listener.windowEvents, 0);
    }

}  // namespace BECore::Tests

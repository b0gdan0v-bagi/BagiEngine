#include <BECore/Config/ConfigNames.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/UIInputEvents.h>
#include <Events/ConfigEvents.h>
#include <SDL3/SDL_mouse.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr SDL_JoystickID kFirstPad = 3;
        constexpr SDL_JoystickID kSecondPad = 4;
        constexpr uint32_t kMouse = 1;
        constexpr uint32_t kFinger = kFingerPointerBase;

        constexpr StringView kBindings = R"(<root>
  <actions>
    <item action="Fire" key="Space"/>
    <item action="Fire" mouse="left"/>
    <item action="Fire" button="a"/>
    <item action="Trigger" gamepadAxis="righttrigger"/>
    <item action="Duck" gamepadAxis="lefty" threshold="-0.6"/>
    <item action="Also" key="Space"/>
  </actions>
  <axes>
    <item axis="Move" negativeKey="Left" positiveKey="Right"/>
    <item axis="Move" negativeButton="dpleft" positiveButton="dpright"/>
    <item axis="Move" gamepadAxis="leftx" deadzone="0.25"/>
  </axes>
</root>)";

        constexpr StringView kMouseBindings = R"(<root>
  <axes>
    <item axis="LookX" mouse="x"/>
    <item axis="LookY" mouse="y" sensitivity="-0.5"/>
  </axes>
</root>)";

        InputActions ReadBindings(StringView xml) {
            XmlDeserializer reader;
            EXPECT_TRUE(reader.LoadFromString(xml));
            InputActions bindings;
            bindings.Deserialize(reader);
            EXPECT_FALSE(reader.HasErrors());
            return bindings;
        }

        /// Does what it was given at the first action it hears
        class FirstActionHook : public SubscriptionHolder {
        public:
            explicit FirstActionHook(MoveOnlyFunction<void()> hook) : _hook(std::move(hook)) {
                Subscribe<InputEvents::ActionEvent, &FirstActionHook::OnAction>(this);
            }

        private:
            void OnAction() {
                if (_hook) {
                    std::exchange(_hook, {})();
                }
            }

            MoveOnlyFunction<void()> _hook;
        };

    }  // namespace

    class InputMapTest : public ::testing::Test {
    protected:
        InputMapTest() {
            _map.SetBindings(ReadBindings(kBindings));
        }

        InputMap _map;
    };

    TEST_F(InputMapTest, EachKindOfSourcePressesItsAction) {
        ActionLog log;

        _map.SetKey(SDL_SCANCODE_SPACE, true);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));
        _map.SetKey(SDL_SCANCODE_SPACE, false);
        EXPECT_FALSE(_map.IsDown("Fire"_intern));

        _map.SetMouseButton(SDL_BUTTON_LEFT, kMouse, true);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));
        _map.SetMouseButton(SDL_BUTTON_LEFT, kMouse, false);

        _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));
        _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
        EXPECT_FALSE(_map.IsAnyHeld());
        EXPECT_EQ(log.Count("Fire"), 3u);
        EXPECT_EQ(log.LastNode(), NodeId{}) << "no node presses a key";
    }

    TEST_F(InputMapTest, AGamepadAxisPressesAnActionPastItsThresholdOnItsSide) {
        ActionLog log;

        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.4f);
        EXPECT_FALSE(_map.IsDown("Trigger"_intern));
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.6f);
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.9f);
        EXPECT_TRUE(_map.IsDown("Trigger"_intern));
        EXPECT_EQ(log.Count("Trigger"), 1u);

        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTY, 0.8f);
        EXPECT_FALSE(_map.IsDown("Duck"_intern));
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTY, -0.8f);
        EXPECT_TRUE(_map.IsDown("Duck"_intern));
    }

    TEST_F(InputMapTest, AnActionHeldByTwoInputsEmitsOnceAndStaysDownUntilBothAreUp) {
        ActionLog log;
        const auto expectDownUntilBothAreUp = [this, &log](auto first, auto second) {
            const size_t before = log.Count("Fire");
            first(true);
            second(true);
            first(false);
            EXPECT_TRUE(_map.IsDown("Fire"_intern));
            second(false);
            EXPECT_FALSE(_map.IsDown("Fire"_intern));
            EXPECT_EQ(log.Count("Fire"), before + 1);
        };
        const auto keyboard = [this](bool down) { _map.SetKey(SDL_SCANCODE_SPACE, down); };

        expectDownUntilBothAreUp(keyboard, [this](bool down) { _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_SOUTH, down); });
        // The same physical input from two holders: each releases its own
        expectDownUntilBothAreUp(keyboard, [this](bool down) { _map.SetKey(SDL_SCANCODE_SPACE, down, InputSource::Control); });
        expectDownUntilBothAreUp([this](bool down) { _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_SOUTH, down); },
                                 [this](bool down) { _map.SetGamepadButton(kSecondPad, SDL_GAMEPAD_BUTTON_SOUTH, down); });
        expectDownUntilBothAreUp([this](bool down) { _map.SetMouseButton(SDL_BUTTON_LEFT, kMouse, down); }, [this](bool down) { _map.SetMouseButton(SDL_BUTTON_LEFT, kFinger, down); });
    }

    TEST_F(InputMapTest, AHeldInputThatIsFedAgainEmitsNothingMore) {
        ActionLog log;
        _map.SetKey(SDL_SCANCODE_SPACE, true);
        _map.SetKey(SDL_SCANCODE_SPACE, true);
        EXPECT_EQ(log.Count("Fire"), 1u);
    }

    TEST_F(InputMapTest, AnAxisIsTheLargestMagnitudeOfItsRows) {
        _map.SetKey(SDL_SCANCODE_LEFT, true);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -1.0f);
        _map.SetKey(SDL_SCANCODE_RIGHT, true);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), 0.0f);
        _map.ReleaseAll();

        _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), 1.0f);
        _map.ReleaseAll();

        // Inside the deadzone the stick reads 0, outside it the rest of the travel is rescaled
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTX, 0.2f);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), 0.0f);
        EXPECT_FALSE(_map.IsAnyHeld());
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTX, -0.625f);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -0.5f);
        EXPECT_TRUE(_map.IsAnyHeld());
        _map.SetKey(SDL_SCANCODE_RIGHT, true);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), 1.0f);
    }

    TEST_F(InputMapTest, ARemovedPadReleasesWhatItHeldAndNothingOfTheOthers) {
        _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
        _map.SetGamepadButton(kSecondPad, SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);

        _map.RemoveGamepad(kFirstPad);

        EXPECT_FALSE(_map.IsDown("Fire"_intern));
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -1.0f);
    }

    TEST_F(InputMapTest, PadsThatLetGoNeverUseUpThePlaces) {
        for (SDL_JoystickID pad = 1; pad <= InputMap::kMaxGamepads + 1; ++pad) {
            _map.SetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
            EXPECT_TRUE(_map.IsDown("Fire"_intern)) << pad;
            _map.SetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
        }
    }

    TEST_F(InputMapTest, InjectedInputHoldsBesideTheBindings) {
        ActionLog log;

        _map.SetInjectedAction("Fire"_intern, true);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));
        EXPECT_TRUE(_map.PressAction("Fire"_intern));
        EXPECT_EQ(log.Count("Fire"), 1u);
        _map.SetInjectedAction("Fire"_intern, false);

        EXPECT_TRUE(_map.PressAction("Fire"_intern));
        EXPECT_FALSE(_map.IsDown("Fire"_intern));
        EXPECT_EQ(log.Count("Fire"), 2u);
        EXPECT_FALSE(_map.PressAction("Unmapped"_intern));
        EXPECT_EQ(log.Total(), 2u);

        _map.SetInjectedAxis("Move"_intern, -0.5f);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -0.5f);
        _map.SetInjectedAxis("Move"_intern, 0.0f);
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapTest, AnOnScreenControlHoldsForItsPointerUntilItTakesItBack) {
        ActionLog log;

        _map.SetPointerAction(kFinger, "Fire"_intern, true);
        _map.SetPointerAction(kFinger, "Fire"_intern, true);
        _map.SetPointerAxis(kFinger, "Move"_intern, -0.5f);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -0.5f);
        EXPECT_EQ(log.Count("Fire"), 1u);

        _map.SetPointerAction(kFinger, "Fire"_intern, false);
        EXPECT_FALSE(_map.IsDown("Fire"_intern));
        EXPECT_TRUE(_map.IsAnyHeld());
        _map.SetPointerAxis(kFinger, "Move"_intern, 0.0f);
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapTest, TwoPointersKeepAnActionUntilBothLetGoAndTheLargestAxisValueWins) {
        ActionLog log;

        _map.SetPointerAction(kFinger, "Fire"_intern, true);
        _map.SetPointerAction(kFinger + 1, "Fire"_intern, true);
        _map.SetPointerAxis(kFinger, "Move"_intern, 0.25f);
        _map.SetPointerAxis(kFinger + 1, "Move"_intern, -0.75f);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -0.75f);

        _map.ReleasePointer(kFinger + 1);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), 0.25f);
        _map.ReleasePointer(kFinger);
        EXPECT_FALSE(_map.IsAnyHeld());
        EXPECT_EQ(log.Count("Fire"), 1u);
    }

    TEST_F(InputMapTest, APointerHoldEndsByTheLeftUpOfItsPointerAndByNoOtherRelease) {
        _map.SetPointerAction(kFinger, "Fire"_intern, true);

        _map.SetMouseButton(SDL_BUTTON_RIGHT, kFinger, false);
        _map.SetMouseButton(SDL_BUTTON_LEFT, kMouse, false);
        _map.SetInjectedAction("Fire"_intern, false);
        EXPECT_TRUE(_map.IsDown("Fire"_intern));

        _map.SetMouseButton(SDL_BUTTON_LEFT, kFinger, false);
        EXPECT_FALSE(_map.IsDown("Fire"_intern));

        _map.SetPointerAction(kFinger, "Fire"_intern, true);
        _map.SetPointerAxis(kMouse, "Move"_intern, 1.0f);
        _map.ReleasePointers();
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapTest, APointerHoldsNeitherAnUnmappedNameNorAMouseAxis) {
        _map.SetPointerAction(kFinger, "Unmapped"_intern, true);
        _map.SetPointerAxis(kFinger, "Unmapped"_intern, 1.0f);
        EXPECT_FALSE(_map.IsAnyHeld());

        _map.SetBindings(ReadBindings(kMouseBindings));
        _map.SetPointerAxis(kFinger, "LookX"_intern, 1.0f);
        EXPECT_FLOAT_EQ(_map.GetAxis("LookX"_intern), 0.0f);
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapTest, ReleaseAllForgetsEveryHolder) {
        _map.SetKey(SDL_SCANCODE_SPACE, true);
        _map.SetMouseButton(SDL_BUTTON_LEFT, kFinger, true);
        _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
        _map.SetInjectedAxis("Move"_intern, 1.0f);
        _map.SetPointerAction(kFinger, "Also"_intern, true);
        ActionLog log;

        _map.ReleaseAll();
        EXPECT_FALSE(_map.IsAnyHeld());
        EXPECT_EQ(log.Total(), 0u);
        _map.SetKey(SDL_SCANCODE_LEFT, true);
        EXPECT_FALSE(_map.IsDown("Fire"_intern));
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), -1.0f);
    }

    TEST_F(InputMapTest, AMouseAxisIsTheMovementAddedForOneFrameTimesTheSensitivity) {
        _map.SetBindings(ReadBindings(kMouseBindings));
        const PoolString x = "LookX"_intern;
        const PoolString y = "LookY"_intern;

        _map.AddMouseMovement(30.0f, 8.0f);
        _map.AddMouseMovement(12.0f, -2.0f);
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 0.0f);
        EXPECT_TRUE(_map.IsAnyHeld()) << "the frame that takes the movement has to run";
        _map.LatchMouseMovement();
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 42.0f);
        EXPECT_FLOAT_EQ(_map.GetAxis(y), -3.0f);

        // What is added now belongs to the next frame, also when another feed recomputes the map
        _map.AddMouseMovement(1.0f, 0.0f);
        _map.SetKey(SDL_SCANCODE_SPACE, true);
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 42.0f);
        _map.LatchMouseMovement();
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 1.0f);
        _map.LatchMouseMovement();
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 0.0f);
        EXPECT_FLOAT_EQ(_map.GetAxis(y), 0.0f);
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapTest, ReleaseAllForgetsTheMovementAndAnInjectedValueLeavesAMouseAxisAlone) {
        _map.SetBindings(ReadBindings(kMouseBindings));
        const PoolString x = "LookX"_intern;
        _map.AddMouseMovement(5.0f, 0.0f);
        _map.LatchMouseMovement();
        _map.AddMouseMovement(7.0f, 0.0f);

        _map.ReleaseAll();
        EXPECT_FALSE(_map.IsAnyHeld());
        _map.LatchMouseMovement();
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 0.0f);

        EXPECT_TRUE(_map.IsMouseAxis(x));
        _map.SetInjectedAxis(x, 1.0f);
        EXPECT_FLOAT_EQ(_map.GetAxis(x), 0.0f);
    }

    TEST_F(InputMapTest, ABadMouseRowIsReportedOnceAndSkipped) {
        InputActions bindings = ReadBindings(R"(<root>
  <axes>
    <item axis="Side" mouse="z"/>
    <item axis="Flat" mouse="x" sensitivity="0"/>
    <item axis="Both" mouse="x" gamepadAxis="leftx"/>
    <item axis="Stick" gamepadAxis="rightx"/>
    <item axis="Stick" mouse="x"/>
    <item axis="Look" mouse="x"/>
    <item axis="Look" positiveKey="Right"/>
    <item axis="Nan" mouse="y"/>
  </axes>
</root>)");
        bindings._axes.back()._sensitivity = std::numeric_limits<float>::quiet_NaN();
        LogRecorder log;
        _map.SetBindings(bindings);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"InputActions:"}), 6u);
        ASSERT_EQ(_map.GetAxes().size(), 2u);
        EXPECT_FALSE(_map.IsMouseAxis("Stick"_intern));
        EXPECT_TRUE(_map.IsMouseAxis("Look"_intern));
    }

    TEST_F(InputMapTest, ABadRowIsReportedOnceAndSkipped) {
        LogRecorder log;
        _map.SetBindings(ReadBindings(R"(<root>
  <actions>
    <item action="Typo" key="Spcae"/>
    <item action="Both" key="Space" button="a"/>
    <item action="Nothing"/>
    <item key="Space"/>
    <item action="Pad" button="cross-eyed"/>
    <item action="Flat" gamepadAxis="leftx" threshold="0"/>
    <item action="Side" mouse="thumb"/>
    <item action="Good" key="G"/>
  </actions>
  <axes>
    <item axis="Good" negativeKey="Left" positiveKey="Right"/>
    <item axis="Mixed" negativeKey="Left" gamepadAxis="leftx"/>
    <item axis="Half" negativeKey="Nope" positiveKey="Right"/>
    <item axis="Dead" gamepadAxis="leftx" deadzone="1"/>
    <item axis="Move" positiveKey="Right"/>
  </axes>
</root>)"));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"InputActions:"}), 11u);
        ASSERT_EQ(_map.GetActions().size(), 1u);
        EXPECT_EQ(_map.GetActions()[0], "Good"_intern);
        ASSERT_EQ(_map.GetAxes().size(), 1u);
        _map.SetKey(SDL_SCANCODE_RIGHT, true);
        EXPECT_FLOAT_EQ(_map.GetAxis("Move"_intern), 1.0f);
    }

    TEST_F(InputMapTest, AHandlerMayRebuildReleaseAndFeedTheMapItHearsFrom) {
        ActionLog log;
        const FirstActionHook hook([this] {
            _map.ReleaseAll();
            _map.SetKey(SDL_SCANCODE_SPACE, true);
            _map.SetBindings({});
        });

        _map.SetKey(SDL_SCANCODE_SPACE, true);

        // Both actions of the key went down before the first handler ran, and both went down again inside it
        EXPECT_EQ(log.Count("Fire"), 2u);
        EXPECT_EQ(log.Count("Also"), 2u);
        EXPECT_FALSE(_map.HasAction("Fire"_intern));
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapTest, AWarmFeedAndReadAllocateNothing) {
        InputActions bindings = ReadBindings(kBindings);
        bindings._axes.push_back(ReadBindings(kMouseBindings)._axes.front());
        _map.SetBindings(bindings);
        const PoolString fire = "Fire"_intern;
        const PoolString move = "Move"_intern;
        float sum = 0.0f;
        const auto round = [&] {
            _map.SetKey(SDL_SCANCODE_SPACE, true);
            _map.SetKey(SDL_SCANCODE_RIGHT, true);
            _map.SetMouseButton(SDL_BUTTON_LEFT, kMouse, true);
            _map.SetGamepadButton(kFirstPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
            _map.SetGamepadAxis(kFirstPad, SDL_GAMEPAD_AXIS_LEFTX, 0.9f);
            sum += _map.GetAxis(move) + (_map.IsDown(fire) && _map.IsAnyHeld() ? 1.0f : 0.0f);
            _map.AddMouseMovement(3.0f, 1.0f);
            _map.LatchMouseMovement();
            _map.LatchMouseMovement();
            _map.SetInjectedAction(fire, true);
            _map.RemoveGamepad(kFirstPad);
            _map.SetPointerAction(kFinger, fire, true);
            _map.SetPointerAxis(kFinger, move, -1.0f);
            _map.ReleasePointer(kFinger);
            _map.ReleaseAll();
        };
        round();

        ExpectNoAllocations(round);
        EXPECT_NE(sum, 0.0f);
    }

    class InputMapConfigTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            CoreManager::GetInputMap().Reload();
        }
    };

    TEST_F(InputMapConfigTest, TheShippedBindingsLoadCleanAndMoveAndJump) {
        InputMap& map = CoreManager::GetInputMap();
        LogRecorder log;
        map.Reload();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"InputActions"}), 0u);

        map.SetKey(SDL_SCANCODE_SPACE, true);
        map.SetKey(SDL_SCANCODE_A, true);
        map.SetKey(SDL_SCANCODE_UP, true);
        EXPECT_TRUE(map.IsDown("Jump"_intern));
        EXPECT_FLOAT_EQ(map.GetAxis("MoveX"_intern), -1.0f);
        EXPECT_FLOAT_EQ(map.GetAxis("MoveY"_intern), -1.0f);
        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("Jump"_intern));
    }

    TEST_F(InputMapConfigTest, AHeldFrameKeepsTheMouseMovementForTheNextGameFrame) {
        InputMap& map = CoreManager::GetInputMap();
        map.Reload();
        EngineEnvironment::UseSceneManager(New<SceneManager>());
        const PoolString look = "LookX"_intern;
        map.AddMouseMovement(4.0f, 0.0f);

        EngineEnvironment::UpdateGame(FrameKind::Held);
        EXPECT_FLOAT_EQ(map.GetAxis(look), 0.0f);
        EngineEnvironment::UpdateGame(FrameKind::Stepped);
        EXPECT_FLOAT_EQ(map.GetAxis(look), 4.0f);
        EngineEnvironment::UpdateGame(FrameKind::Running);
        EXPECT_FLOAT_EQ(map.GetAxis(look), 0.0f);

        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(InputMapConfigTest, AChangeOfTheActiveSceneReleasesEveryPointerHoldAndNoOtherInput) {
        InputMap& map = CoreManager::GetInputMap();
        map.Reload();
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="Game"/><scene type="Scene" name="Menu"/></scenes></SceneManager>)"));
        const IntrusivePtr<SceneManager> scenes = LoadTestScenes(reader);
        ASSERT_FALSE(reader.HasErrors());
        scenes->Initialize();
        map.SetPointerAction(kFinger, "Jump"_intern, true);
        map.SetPointerAxis(kFinger + 1, "MoveX"_intern, 1.0f);
        map.SetKey(SDL_SCANCODE_UP, true);

        scenes->SetActiveScene("Game"_intern);
        EXPECT_TRUE(map.IsDown("Jump"_intern)) << "the scene is active already";

        scenes->SetActiveScene("Menu"_intern);
        EXPECT_FALSE(map.IsDown("Jump"_intern));
        EXPECT_FLOAT_EQ(map.GetAxis("MoveX"_intern), 0.0f);
        EXPECT_FLOAT_EQ(map.GetAxis("MoveY"_intern), -1.0f);
    }

    TEST_F(InputMapConfigTest, AChangedConfigRebuildsTheMapAndReleasesAll) {
        InputMap& map = CoreManager::GetInputMap();
        map.SetKey(SDL_SCANCODE_SPACE, true);
        TestTempFolder folder("BagiInputMap");
        folder.Write("InputActions.xml", R"(<root><actions><item action="Reloaded" key="Space"/></actions></root>)");
        const ScopedShippedConfig config(Path(folder.PathOf("")));

        ConfigEvents::ConfigChangedEvent::Emit(ConfigNames::inputActions);

        EXPECT_TRUE(map.HasAction("Reloaded"_intern));
        EXPECT_FALSE(map.HasAction("Jump"_intern));
        EXPECT_FALSE(map.IsAnyHeld());
        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("Reloaded"_intern));
    }

}  // namespace BECore::Tests

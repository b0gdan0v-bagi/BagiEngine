#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Time/PlayPause.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <Events/SDLEvents.h>
#include <SDL3/SDL_keycode.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kBindings = R"(<root>
  <actions>
    <item action="ControlJump" key="Space"/>
    <item action="ControlJump" key="Escape"/>
  </actions>
  <axes>
    <item axis="ControlMove" negativeKey="Left" positiveKey="Right"/>
    <item axis="ControlLook" mouse="y"/>
  </axes>
</root>)";

        /// An action that only a button sends: no binding names it
        constexpr auto kUnbound = "ControlUnbound"_intern;

        /// What reaches game code
        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<InputEvents::ActionEvent, &Recorder::OnAction>(this);
                Subscribe<SDLEvents::KeyDownEvent, &Recorder::OnKeyDown>(this);
                Subscribe<SDLEvents::KeyUpEvent, &Recorder::OnKeyUp>(this);
            }

            Vector<PoolString> actions;
            Vector<SDL_Keycode> downs;
            Vector<SDL_Keycode> ups;

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                actions.push_back(event.action);
            }
            void OnKeyDown(const SDLEvents::KeyDownEvent& event) {
                downs.push_back(event.key);
            }
            void OnKeyUp(const SDLEvents::KeyUpEvent& event) {
                ups.push_back(event.key);
            }
        };

        /// Takes every Back, like a canvas with an open window
        class BackTaker : public IUIInputHandler {
        public:
            BackTaker() {
                CoreManager::GetUIInput().Register(*this, 0);
            }
            ~BackTaker() override {
                CoreManager::GetUIInput().Unregister(*this);
            }

            bool OnBack() override {
                ++backs;
                return true;
            }

            int backs = 0;
        };

    }  // namespace

    class InputMapControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(kBindings));
            InputActions bindings;
            bindings.Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _map.SetBindings(bindings);
            CoreManager::GetActionsLibrary().Add(kUnbound);
            RegisterInputMapControl(_service, _map);
        }

        void TearDown() override {
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetActionsLibrary().Remove(kUnbound);
        }

        ControlReply Call(StringView method, StringView paramsText = "{}") {
            return CallControlText(_service, ++_nextId, method, paramsText);
        }

        /// The row of @p name in the list @p list of an answer
        static JsonView Row(const ControlReply& reply, StringView list, StringView name) {
            const JsonView rows = MemberOf(reply.Result(), list);
            for (const JsonView row : rows.Items()) {
                if (StringOf(row, "name") == name) {
                    return row;
                }
            }
            return {};
        }

        static Optional<bool> Down(const ControlReply& reply) {
            return BoolOf(Row(reply, "actions", "ControlJump"), "down");
        }

        static double Move(const ControlReply& reply) {
            return NumberOf(Row(reply, "axes", "ControlMove"), "value");
        }

        static double Look(const ControlReply& reply) {
            return NumberOf(Row(reply, "axes", "ControlLook"), "value");
        }

        InputMap _map;
        ControlService _service;
        Recorder _recorder;
        int64_t _nextId = 0;
    };

    TEST_F(InputMapControlTest, AKeyStaysHeldThroughAPauseUntilItsKeyUp) {
        CoreManager::GetPause().SetPaused(true);

        EXPECT_EQ(Down(Call("key_down", R"({"key":"Space"})")), true);
        EXPECT_EQ(_recorder.actions, (Vector<PoolString>{"ControlJump"_intern}));
        EXPECT_EQ(_recorder.downs, (Vector<SDL_Keycode>{SDLK_SPACE}));
        EXPECT_EQ(Down(Call("input_state")), true);

        EXPECT_EQ(Down(Call("key_up", R"({"key":"Space"})")), false);
        EXPECT_EQ(_recorder.ups, (Vector<SDL_Keycode>{SDLK_SPACE}));
        EXPECT_EQ(_recorder.actions.size(), 1u) << "a release emits nothing";
    }

    TEST_F(InputMapControlTest, AnEscapeThatClosesAWindowPressesNoAction) {
        {
            const BackTaker window;
            EXPECT_EQ(Down(Call("key_down", R"({"key":"Escape"})")), false);
            EXPECT_EQ(window.backs, 1);
            EXPECT_TRUE(_recorder.actions.empty());
            EXPECT_TRUE(_recorder.downs.empty());
            Call("key_up", R"({"key":"Escape"})");
        }

        EXPECT_EQ(Down(Call("key_down", R"({"key":"Escape"})")), true) << "with no window it is a key like any other";
        EXPECT_EQ(_recorder.downs, (Vector<SDL_Keycode>{SDLK_ESCAPE}));
    }

    TEST_F(InputMapControlTest, AKeyOfAnAxisMovesIt) {
        EXPECT_EQ(Move(Call("key_down", R"({"key":"Right"})")), 1.0);
        EXPECT_EQ(Move(Call("key_up", R"({"key":"Right"})")), 0.0);
    }

    TEST_F(InputMapControlTest, AnActionIsPressedOrHeldByName) {
        EXPECT_EQ(Down(Call("input_action", R"({"name":"ControlJump"})")), false) << "a press holds nothing";
        EXPECT_EQ(Down(Call("input_action", R"({"name":"ControlJump","state":"down"})")), true);
        EXPECT_EQ(Down(Call("input_action", R"({"name":"ControlJump","state":"up"})")), false);
        EXPECT_EQ(_recorder.actions, (Vector<PoolString>{"ControlJump"_intern, "ControlJump"_intern}));

        EXPECT_TRUE(Call("input_action", R"({"name":"ControlUnbound"})").IsOk());
        EXPECT_EQ(_recorder.actions.back(), PoolString(kUnbound));
    }

    TEST_F(InputMapControlTest, AnAxisIsSetByNameAndZeroReleasesIt) {
        EXPECT_EQ(Move(Call("input_action", R"({"name":"ControlMove","value":-0.5})")), -0.5);
        EXPECT_EQ(Move(Call("input_state")), -0.5);
        EXPECT_EQ(Move(Call("input_action", R"({"name":"ControlMove","value":0})")), 0.0);
    }

    TEST_F(InputMapControlTest, ABadRequestChangesAndInternsNothing) {
        const struct {
            StringView method;
            StringView params;
        } cases[] = {
            {"key_down", "{}"},
            {"key_down", R"({"key":7})"},
            {"key_down", R"({"key":"NoSuchKey"})"},
            {"key_up", R"({"key":""})"},
            {"input_action", "{}"},
            {"input_action", R"({"name":"NoSuchNameOfInputControl"})"},
            {"input_action", R"({"name":"ControlJump","value":1})"},
            {"input_action", R"({"name":"ControlJump","state":"held"})"},
            {"input_action", R"({"name":"ControlUnbound","state":"down"})"},
            {"input_action", R"({"name":"ControlMove"})"},
            {"input_action", R"({"name":"ControlMove","value":1.5})"},
            {"input_action", R"({"name":"ControlMove","value":1e999})"},
            {"input_action", R"({"name":"ControlMove","value":1,"state":"down"})"},
            {"input_action", R"({"name":"ControlLook","value":1})"},
            {"mouse_move", "{}"},
            {"mouse_move", R"({"dx":null})"},
            {"mouse_move", R"({"dx":"1"})"},
            {"mouse_move", R"({"dy":1e999})"},
            {"mouse_move", R"({"dx":1,"capture":1})"},
        };
        for (const auto& entry : cases) {
            EXPECT_EQ(Call(entry.method, entry.params).ErrorCode(), "invalid_params") << entry.method.data() << ' ' << entry.params.data();
        }
        EXPECT_TRUE(_recorder.actions.empty());
        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_TRUE(_recorder.ups.empty());
        EXPECT_FALSE(_map.IsAnyHeld());
        EXPECT_FALSE(CoreManager::GetCursorCapture().IsRequested());
        const String mouse = Call("input_action", R"({"name":"ControlLook","value":1})").ErrorMessage();
        EXPECT_NE(mouse.find("mouse_move"), String::npos) << mouse.c_str();
        EXPECT_FALSE(PoolString::Find(StringView{"NoSuchNameOfInputControl"}).has_value()) << "a refused name is not interned";
    }

    TEST_F(InputMapControlTest, WhileTheScenesAreEditedNothingIsPressedAndEverythingReleases) {
        EXPECT_TRUE(Call("key_down", R"({"key":"Space"})").IsOk());
        CoreManager::GetPlaySession().BeginEditing();
        _recorder.actions.clear();
        _recorder.downs.clear();

        EXPECT_EQ(Call("key_down", R"({"key":"Right"})").ErrorCode(), "no_active_app");
        EXPECT_EQ(Call("input_action", R"({"name":"ControlJump"})").ErrorCode(), "no_active_app");
        EXPECT_EQ(Call("input_action", R"({"name":"ControlUnbound"})").ErrorCode(), "no_active_app");
        EXPECT_EQ(Call("input_action", R"({"name":"ControlMove","value":1})").ErrorCode(), "no_active_app");
        EXPECT_TRUE(_recorder.actions.empty());
        EXPECT_TRUE(_recorder.downs.empty());

        EXPECT_TRUE(Call("input_action", R"({"name":"ControlJump","state":"up"})").IsOk());
        EXPECT_TRUE(Call("input_action", R"({"name":"ControlMove","value":0})").IsOk());
        EXPECT_EQ(Down(Call("key_up", R"({"key":"Space"})")), false);
        EXPECT_FALSE(_map.IsAnyHeld());
    }

    TEST_F(InputMapControlTest, AnAnswerToAPressHasWhatTheCallDrivesAndWhatIsHeld) {
        const auto rows = [](const ControlReply& reply) { return Format("{} {}", RawOf(reply.Result(), "actions"), RawOf(reply.Result(), "axes")); };

        EXPECT_EQ(rows(Call("key_down", R"({"key":"A"})")), "[] []") << "a key that no row binds drives nothing";
        EXPECT_EQ(rows(Call("input_action", R"({"name":"ControlUnbound"})")), "[] []");
        EXPECT_EQ(rows(Call("key_down", R"({"key":"Left"})")), R"([] [{"name":"ControlMove","value":-1.0}])");
        EXPECT_EQ(rows(Call("key_down", R"({"key":"Space"})")), R"([{"down":true,"name":"ControlJump"}] [{"name":"ControlMove","value":-1.0}])") << "the held axis stays listed";
        EXPECT_EQ(rows(Call("key_up", R"({"key":"Left"})")), R"([{"down":true,"name":"ControlJump"}] [{"name":"ControlMove","value":0.0}])");
        EXPECT_EQ(rows(Call("key_up", R"({"key":"Space"})")), R"([{"down":false,"name":"ControlJump"}] [])");
        EXPECT_EQ(rows(Call("input_state")), R"([{"down":false,"name":"ControlJump"}] [{"name":"ControlMove","value":0.0},{"name":"ControlLook","value":0.0}])") << "the whole map";
    }

    TEST_F(InputMapControlTest, TheMouseMovementOfCallsAddsUpForTheNextGameFrame) {
        CoreManager::GetPause().SetPaused(true);
        EXPECT_EQ(Look(Call("mouse_move", R"({"dy":3,"dx":100})")), 0.0) << "nothing moves before a game frame takes it";
        EXPECT_TRUE(Call("mouse_move", R"({"dy":4})").IsOk());
        EXPECT_TRUE(Call("mouse_move", R"({"dx":5,"capture":null})").IsOk());
        _map.LatchMouseMovement();
        EXPECT_EQ(Look(Call("input_state")), 7.0);
        _map.LatchMouseMovement();
        EXPECT_EQ(Look(Call("input_state")), 0.0);
    }

    TEST_F(InputMapControlTest, MouseMoveAsksForTheCursorAndGivesItBack) {
        const ControlReply captured = Call("mouse_move", R"({"capture":true})");
        EXPECT_EQ(BoolOf(captured.Result(), "cursorRequested"), true);
        EXPECT_EQ(BoolOf(captured.Result(), "cursorCaptured"), true);

        CoreManager::GetPause().SetPaused(true);
        const ControlReply paused = Call("input_state");
        EXPECT_EQ(BoolOf(paused.Result(), "cursorRequested"), true);
        EXPECT_EQ(BoolOf(paused.Result(), "cursorCaptured"), false) << "a pause only suspends it";

        EXPECT_EQ(BoolOf(Call("mouse_move", R"({"capture":false})").Result(), "cursorRequested"), false);
    }

    TEST_F(InputMapControlTest, WhileTheScenesAreEditedTheMouseOnlyGivesTheCursorBack) {
        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_EQ(Call("mouse_move", R"({"dx":1})").ErrorCode(), "no_active_app");
        EXPECT_EQ(Call("mouse_move", R"({"capture":true})").ErrorCode(), "no_active_app");
        EXPECT_TRUE(Call("mouse_move", R"({"capture":false})").IsOk());
        EXPECT_FALSE(CoreManager::GetCursorCapture().IsRequested());
        EXPECT_FALSE(_map.IsAnyHeld());
    }

}  // namespace BECore::Tests

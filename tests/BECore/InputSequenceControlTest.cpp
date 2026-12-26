// `input_play`: keys, actions and frames in one call (Input/InputSequenceControl)

#include <BECore/Control/ControlLog.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/InputSequenceControl.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/LogSite.h>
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
  <actions><item action="SequenceJump" key="Space"/></actions>
  <axes><item axis="SequenceMove" negativeKey="Left" positiveKey="Right"/><item axis="SequenceLook" mouse="x"/></axes>
</root>)";

        constexpr StringView kCategory = "FakeScripts";

        /// Past any sequence of these cases: a call that never answers fails the case instead of hanging it
        constexpr int kFrameLimit = 100;

        void ScriptError() {
            LogEvent::Emit(LogLevel::Error, "boom", LogSite{"src/Modules/FakeScripts/Host.cpp", 1});
        }

        class SequenceRecorder : public SubscriptionHolder {
        public:
            SequenceRecorder() {
                Subscribe<InputEvents::ActionEvent, &SequenceRecorder::OnAction>(this);
                Subscribe<SDLEvents::KeyDownEvent, &SequenceRecorder::OnKeyDown>(this);
                Subscribe<SDLEvents::KeyUpEvent, &SequenceRecorder::OnKeyUp>(this);
            }

            int actions = 0;
            int downs = 0;
            int ups = 0;
            bool failOnAction = false;  // as a script handler that fails on the press

        private:
            void OnAction(const InputEvents::ActionEvent&) {
                ++actions;
                if (failOnAction) {
                    ScriptError();
                }
            }
            void OnKeyDown(const SDLEvents::KeyDownEvent&) {
                ++downs;
            }
            void OnKeyUp(const SDLEvents::KeyUpEvent&) {
                ++ups;
            }
        };

        /// How the frames of a call are made: by the steps of the manual clock, or by a real clock that the person paused
        enum class SequenceClock : uint8_t { Manual, PausedReal };  //-NoStd: the parameter of a parameterized test, no reflection

        class InputSequenceControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                LogEvent::Flush();  // lines that an earlier test of this process left in the ring buffer are not this test's
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(kBindings));
                InputActions bindings;
                bindings.Deserialize(reader);
                ASSERT_FALSE(reader.HasErrors());
                _map.SetBindings(bindings);
                _service.Log().Start();
                _service.SetScriptErrorCategory(kCategory);
                _service.SetPause(&_pause);
                _pause.SetPaused(true);
                RegisterInputSequenceControl(_service, _map);
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
            }

            void Post(StringView params) {
                _service.Post(
                    MakeRequestText(1, "input_play", params), [this](const String& reply) { _reply = ControlReply(StringView(reply.c_str(), reply.size())); }, _service.OpenLocalClient("agent"));
            }

            /// What is held: the jump and the direction of the move
            String Held() const {
                const float move = _map.GetAxis("SequenceMove"_intern);
                return Format("{}{}", _map.IsDown("SequenceJump"_intern) ? "J" : "-", move > 0.0f ? "R" : (move < 0.0f ? "L" : "-"));
            }

            /**
             * @brief Plays the loop of the application until the call answers and notes what each frame of game time saw held.
             *
             * @p beforeFrame is called with the number of frames so far, inside the frame that follows
             */
            String Run(SequenceClock clock, FunctionRef<void(int)> beforeFrame) {
                _service.SetManualClock(clock == SequenceClock::Manual);
                if (clock == SequenceClock::Manual) {
                    _service.Drain();
                }
                String seen;
                int frames = 0;
                for (int i = 0; i < kFrameLimit && !_reply.View().IsObject(); ++i) {
                    const FrameDecision frame = _pause.BeginFrame();
                    if (clock == SequenceClock::PausedReal) {
                        _service.Drain();
                    }
                    if (frame.kind == FrameKind::Stepped) {
                        beforeFrame(frames++);
                        seen += seen.empty() ? "" : " ";
                        seen += Held();
                    }
                    _service.EndFrame();
                }
                return seen;
            }

            String Run(SequenceClock clock) {
                return Run(clock, [](int) {});
            }

            PlayPause _pause;
            InputMap _map;
            ControlService _service;
            SequenceRecorder _recorder;
            ControlReply _reply;
        };

    }  // namespace

    TEST_F(InputSequenceControlTest, TheStepsRunInOrderForTheirFramesOnEitherClock) {
        constexpr StringView kSteps = R"({"steps":[
            {"key":"Space","hold":2},
            {"name":"SequenceMove","value":-1,"wait":0,"times":2},
            {},
            {"name":"SequenceJump"}]})";

        for (const SequenceClock clock : {SequenceClock::Manual, SequenceClock::PausedReal}) {
            SCOPED_TRACE(static_cast<int>(clock));
            _reply = {};
            _recorder.actions = 0;

            Post(kSteps);
            const String seen = Run(clock);

            EXPECT_EQ(seen, "J- J- -- -L -L -- -- J- --");
            EXPECT_EQ(_recorder.actions, 2);
            ASSERT_TRUE(_reply.IsOk()) << String(_reply.Text()).c_str();
            EXPECT_EQ(BoolOf(_reply.Result(), "done"), Optional<bool>(true));
            EXPECT_EQ(IntOf(_reply.Result(), "played"), Optional<int64_t>(4));
            EXPECT_EQ(IntOf(_reply.Result(), "frames"), Optional<int64_t>(9));
            EXPECT_EQ(BoolOf(_reply.Result(), "paused"), Optional<bool>(true));
            EXPECT_EQ(RawOf(_reply.Result(), "stoppedAt"), "");
        }
    }

    TEST_F(InputSequenceControlTest, AKeyHeldBeforeItStaysHeldAcrossUnlessAStepPlaysIt) {
        SetControlKey(_map, SDL_SCANCODE_RIGHT, true);  // what key_down does

        Post(R"({"steps":[{"key":"Space"}]})");
        const String across = Run(SequenceClock::Manual);

        EXPECT_EQ(across, "JR -R");
        EXPECT_EQ(Held(), "-R");

        _reply = {};
        Post(R"({"steps":[{"key":"Right"}]})");
        Run(SequenceClock::Manual);

        EXPECT_EQ(Held(), "--");
    }

    TEST_F(InputSequenceControlTest, ABadStepOrTheEditedScenesPressNothing) {
        String tooMany = R"({"steps":[{"key":"Space"})";
        for (size_t i = 0; i < kMaxInputSequenceSteps; ++i) {
            tooMany += ",{}";
        }
        tooMany += "]}";
        const String tooLong = Format(R"({{"steps":[{{"key":"Space"}},{{"hold":{},"wait":0}}]}})", kMaxInputSequenceFrames);
        // The first step of each is good: a later bad one must not leave it pressed
        const StringView bad[] = {
            R"({})",
            R"({"steps":[]})",
            R"({"steps":[{"key":"Space"},7]})",
            R"({"steps":[{"key":"Space"},{"key":"NoSuchKey"}]})",
            R"({"steps":[{"key":"Space"},{"name":"NoSuchNameOfSequence"}]})",
            R"({"steps":[{"key":"Space"},{"key":"A","name":"SequenceJump"}]})",
            R"({"steps":[{"key":"Space"},{"name":"SequenceMove"}]})",
            R"({"steps":[{"key":"Space"},{"name":"SequenceLook","value":1}]})",
            R"({"steps":[{"key":"Space"},{"name":"SequenceJump","value":1}]})",
            R"({"steps":[{"key":"Space"},{"value":1}]})",
            R"({"steps":[{"key":"Space"},{"hold":0}]})",
            R"({"steps":[{"key":"Space"},{"wait":-1}]})",
            R"({"steps":[{"key":"Space"},{"times":1.5}]})",
            R"({"steps":[{"key":"Space"},{"state":"down"}]})",
            R"({"steps":[{"key":"Space"}],"dt":-1})",
            tooMany,
            tooLong,
        };
        const auto refused = [this](StringView params) {
            _reply = {};
            Post(params);
            _service.Drain();
            return _reply.ErrorCode();
        };
        for (const StringView params : bad) {
            EXPECT_EQ(refused(params), "invalid_params") << String(params).substr(0, 200).c_str();
        }
        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_EQ(refused(R"({"steps":[{"key":"Space"}]})"), "no_active_app");

        EXPECT_EQ(_recorder.downs, 0);
        EXPECT_EQ(_recorder.actions, 0);
        EXPECT_FALSE(_service.HasPendingCall());
    }

    TEST_F(InputSequenceControlTest, AScriptErrorStopsItAtItsStepAndReleases) {
        Post(R"({"steps":[{"key":"Left"},{"key":"Space","hold":10},{"key":"Right"}]})");

        const String seen = Run(SequenceClock::Manual, [](int frame) {
            if (frame == 3) {
                ScriptError();
            }
        });

        EXPECT_EQ(seen, "-L -- J- J-");
        EXPECT_EQ(Held(), "--");
        EXPECT_EQ(_recorder.ups, _recorder.downs);
        ASSERT_TRUE(_reply.IsOk()) << String(_reply.Text()).c_str();
        EXPECT_EQ(BoolOf(_reply.Result(), "done"), Optional<bool>(false));
        EXPECT_EQ(IntOf(_reply.Result(), "stoppedAt"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(_reply.Result(), "played"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(_reply.Result(), "frames"), Optional<int64_t>(4));
        EXPECT_EQ(RawOf(_reply.Result(), "scriptErrors"), R"(["boom"])");
    }

    TEST_F(InputSequenceControlTest, AHandlerThatFailsOnThePressStopsItBeforeAFrame) {
        _recorder.failOnAction = true;

        Post(R"({"steps":[{"name":"SequenceJump","hold":10}]})");
        _service.Drain();

        ASSERT_TRUE(_reply.IsOk()) << String(_reply.Text()).c_str();
        EXPECT_EQ(IntOf(_reply.Result(), "frames"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(_reply.Result(), "stoppedAt"), Optional<int64_t>(0));
        EXPECT_EQ(Held(), "--");
    }

    TEST_F(InputSequenceControlTest, TheEndOfThePlayStopsItAndReleases) {
        Post(R"({"steps":[{"key":"Space","hold":10}]})");

        const String seen = Run(SequenceClock::PausedReal, [](int frame) {
            if (frame == 1) {
                CoreManager::GetPlaySession().BeginEditing();
            }
        });

        EXPECT_EQ(seen, "J- J-");
        EXPECT_EQ(Held(), "--");
        EXPECT_EQ(BoolOf(_reply.Result(), "done"), Optional<bool>(false));
    }

    TEST_F(InputSequenceControlTest, AShutdownInTheMiddleLeavesNothingHeld) {
        Post(R"({"steps":[{"key":"Space","hold":10}]})");
        _service.Drain();
        ASSERT_EQ(Held(), "J-");

        _service.Shutdown();

        EXPECT_EQ(_reply.ErrorCode(), "shutting_down");
        EXPECT_EQ(Held(), "--");
        EXPECT_EQ(_recorder.ups, 1);
    }

}  // namespace BECore::Tests

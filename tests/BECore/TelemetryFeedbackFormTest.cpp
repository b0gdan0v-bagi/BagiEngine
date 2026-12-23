// The feedback form (Telemetry/TelemetryFeedbackComponent.h, assets/ui/feedback.ui.xml): a scene with the form on a top layer opens it on the
// channel of the engine, takes the picture of what was there before, and sends what the player typed.

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Telemetry/TelemetryFeedbackComponent.h>
#include <BECore/TelemetryTestSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIScreenTestSupport.h>
#include <Events/InputEvents.h>
#include <Events/RenderEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kOutputWidth = 1280.0f;
        constexpr float kOutputHeight = 720.0f;

        constexpr StringView kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Feedback" layer="90"><components>
      <component type="TelemetryFeedbackComponent"/>
      <component type="UICanvasComponent" source="assets/ui/feedback.ui.xml" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" modal="true" visible="false"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes/></scene>
</scenes></SceneManager>)";

        constexpr StringView kStrings = R"(<UIStrings default="en">
  <language id="en">
    <string key="feedback.title" text="Tell the developers"/>
    <string key="feedback.hint" text="What happened?"/>
    <string key="feedback.note" text="A screenshot, the last log lines and the state of the game go with your text."/>
    <string key="feedback.send" text="Send"/>
    <string key="feedback.cancel" text="Close"/>
    <string key="feedback.saved" text="Saved. It is sent when there is a connection."/>
    <string key="feedback.failed" text="The message could not be saved."/>
  </language>
  <language id="ru">
    <string key="feedback.title" text="Сообщить разработчикам"/>
    <string key="feedback.hint" text="Что случилось?"/>
    <string key="feedback.note" text="Вместе с текстом отправятся снимок экрана, последние строки журнала и состояние игры."/>
    <string key="feedback.send" text="Отправить"/>
    <string key="feedback.cancel" text="Закрыть"/>
    <string key="feedback.saved" text="Сохранено. Отправится, когда будет связь."/>
    <string key="feedback.failed" text="Не удалось сохранить сообщение."/>
  </language>
</UIStrings>)";

        /// Holds a capture request until the test answers it, as a backend does until a frame is presented
        class CapturingRenderer final : public RecordingRenderer {
        public:
            void RequestCapture(CaptureCallback callback) override {
                pending = std::move(callback);
                ++requests;
            }

            void Answer() {
                ASSERT_TRUE(pending);
                pending(PixelBuffer{.width = 2, .height = 2, .rgba = Vector<uint8_t>(16, uint8_t{255})});
                pending = {};
            }

            CaptureCallback pending;
            int requests = 0;
        };

        TelemetryTestClock& Clock() {
            static TelemetryTestClock clock;  // the channel is the engine's and outlives the test
            return clock;
        }

        class TelemetryFeedbackFormTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                auto config = XmlConfig::Create();
                ASSERT_TRUE(config.LoadFromString(kStrings));
                ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(config.GetRoot()).empty());

                _capturing = New<CapturingRenderer>();
                _renderer = _capturing;
                _renderer->width = kOutputWidth;
                _renderer->height = kOutputHeight;
                CoreManager::GetRendererManager().SetRenderer(_renderer);

                Telemetry& telemetry = CoreManager::GetTelemetry();
                telemetry.Open(MakeTelemetryOptions(Clock()));
                telemetry.SetConsent(TelemetryConsent::Granted);
                _transport = &SetFakeTransport(telemetry);
                UniquePtr<FakeTelemetryHost> host = MakeUnique<FakeTelemetryHost>();
                _host = host.get();
                _host->state = "level 3";
                telemetry.SetHost(std::move(host));

                ASSERT_NO_FATAL_FAILURE(LoadScene(kScene));
                EngineEnvironment::UseSceneManager(_manager);
                _manager->SetActiveScene("Main"_intern);
                Frame();
            }

            void TearDown() override {
                Telemetry& telemetry = CoreManager::GetTelemetry();
                telemetry.Close();
                telemetry.SetTransport(nullptr);
                telemetry.SetHost(nullptr);
                EngineEnvironment::UseSceneManager({});
                _capturing.Reset();
                UISceneFixture::TearDown();
            }

            /// One frame of the program: its start, the update, then the draw of the active scene
            void Frame() {
                RenderEvents::NewFrameEvent::Emit();
                _manager->UpdateAll();
                _renderer->ClearCalls();
                _manager->DrawAll();
            }

            static void Emit(PoolString action) {
                InputEvents::ActionEvent::Emit(action, PoolString{});
            }

            /// The form on screen, its picture taken
            void OpenForm() {
                Emit(TelemetryFeedbackNames::open);
                Frame();
                ASSERT_NO_FATAL_FAILURE(_capturing->Answer());
                Frame();
                ASSERT_TRUE(IsShown());
            }

            bool IsShown() const {
                return _canvas->_visible;
            }

            bool IsOpen() const {
                return Require(Require(FindNodeBelow(MainScene().GetRootNode(), "Feedback")).GetComponent<TelemetryFeedbackComponent>()).IsOpen();
            }

            Scene& MainScene() const {
                return Require(_manager->GetSceneByName("Main"_intern));
            }

            static void Type(StringView text) {
                CoreManager::GetUIVars().Set(TelemetryFeedbackNames::textVariable, text);
            }

            static StringView Typed() {
                return CoreManager::GetUIVars().Get(TelemetryFeedbackNames::textVariable);
            }

            bool IsStatusShown(const char* name) const {
                return El(name).style.visible;
            }

            void Click(const char* name) const {
                const Rect rect = El(name).rect;
                const float x = rect.x + rect.w * 0.5f;
                const float y = rect.y + rect.h * 0.5f;
                EXPECT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true))) << name;
                CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
            }

            /// Every piece that waits, posted through the transport
            void Deliver() {
                Telemetry& telemetry = CoreManager::GetTelemetry();
                for (int i = 0; i < 16; ++i) {
                    Clock().Advance(std::chrono::seconds(1));
                    telemetry.Update(Clock().now);
                }
            }

            /// The delivered line of the only TelemetryFeedback, empty when there is none
            String FeedbackLine() const {
                String found;
                for (const FakeTelemetryTransport::Post& post : _transport->delivered) {
                    const size_t at = post.bytes.find("\"event\":\"TelemetryFeedback\"");
                    if (at != String::npos) {
                        EXPECT_TRUE(found.empty()) << "a second feedback";
                        const size_t begin = post.bytes.rfind('\n', at) + 1;
                        found = post.bytes.substr(begin, post.bytes.find('\n', at) - begin);
                    }
                }
                return found;
            }

            size_t CountAttachments() const {
                size_t count = 0;
                for (const FakeTelemetryTransport::Post& post : _transport->delivered) {
                    count += post.kind == TelemetryPieceKind::Attachment ? 1 : 0;
                }
                return count;
            }

            IntrusivePtr<CapturingRenderer> _capturing;
            FakeTelemetryTransport* _transport = nullptr;
            FakeTelemetryHost* _host = nullptr;
        };

        bool Contains(const String& text, StringView part) {
            return StringView(text).find(part) != StringView::npos;
        }

    }  // namespace

    TEST_F(TelemetryFeedbackFormTest, TheShippedScreenFitsTheMatrixInEveryLanguage) {
        for (const char* name : {"FeedbackText", "FeedbackCancelButton", "FeedbackSendButton", "FeedbackSaved", "FeedbackFailed"}) {
            ASSERT_NE(FindElement(name), nullptr) << name;
        }
        El("FeedbackSaved").style.visible = true;
        El("FeedbackFailed").style.visible = true;
        _canvas->Invalidate();
        UICanvasLayout& layout = _canvas->GetLayout();
        _canvas->UpdateLayout(kOutputWidth, kOutputHeight);

        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        options.reportCutText = true;
        ForEachLanguage([&](PoolString language) {
            SCOPED_TRACE(language.ToStringView().data());
            const Vector<UIMatrixFailure> failures = ValidateOnMatrix(layout, options);
            EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
        });
        const String problems = ProblemsInEveryLanguage(layout, {});
        EXPECT_TRUE(problems.empty()) << problems.c_str();
    }

    TEST_F(TelemetryFeedbackFormTest, ThePictureIsTakenBeforeTheFormShows) {
        Emit(TelemetryFeedbackNames::open);
        EXPECT_EQ(_capturing->requests, 1);
        Frame();
        Frame();
        EXPECT_TRUE(IsOpen());
        EXPECT_FALSE(IsShown()) << "the picture has not come yet";

        ASSERT_NO_FATAL_FAILURE(_capturing->Answer());
        Frame();
        EXPECT_TRUE(IsShown());
        Emit(TelemetryFeedbackNames::open);
        EXPECT_EQ(_capturing->requests, 1) << "an open form takes no second draft";
    }

    TEST_F(TelemetryFeedbackFormTest, SendRecordsTheTextWithWhatWasTakenAndSaysSo) {
        ASSERT_NO_FATAL_FAILURE(OpenForm());
        Type("The gem did not fall");
        ASSERT_NO_FATAL_FAILURE(Click("FeedbackSendButton"));
        Frame();

        EXPECT_TRUE(IsShown());
        EXPECT_TRUE(IsStatusShown("FeedbackSaved"));
        EXPECT_FALSE(IsStatusShown("FeedbackFailed"));
        EXPECT_EQ(Typed(), "");
        EXPECT_FALSE(_host->sides.empty()) << "the picture reached the encoder";

        Deliver();
        const String line = FeedbackLine();
        EXPECT_TRUE(Contains(line, "\"text\":\"The gem did not fall\"")) << line.c_str();
        EXPECT_TRUE(Contains(line, "\"scene\":\"Main\"")) << line.c_str();
        EXPECT_TRUE(Contains(line, "screenshot.png")) << line.c_str();
        EXPECT_TRUE(Contains(line, "state.json")) << line.c_str();
        EXPECT_EQ(CountAttachments(), 2u);
    }

    TEST_F(TelemetryFeedbackFormTest, EnterInTheFieldSendsAndBlanksDoNot) {
        ASSERT_NO_FATAL_FAILURE(OpenForm());
        ASSERT_NO_FATAL_FAILURE(Click("FeedbackText"));
        UITextInput& input = CoreManager::GetUIInput().GetTextInput();
        ASSERT_TRUE(input.DispatchText("   "));
        ASSERT_TRUE(input.DispatchKeyDown(SDLK_RETURN, SDL_KMOD_NONE, false));
        EXPECT_FALSE(IsStatusShown("FeedbackSaved"));
        EXPECT_FALSE(IsStatusShown("FeedbackFailed"));

        ASSERT_NO_FATAL_FAILURE(Click("FeedbackText"));
        ASSERT_TRUE(input.DispatchText("stuck"));
        ASSERT_TRUE(input.DispatchKeyDown(SDLK_RETURN, SDL_KMOD_NONE, false));
        EXPECT_TRUE(IsStatusShown("FeedbackSaved"));
        Deliver();
        EXPECT_TRUE(Contains(FeedbackLine(), "\"text\":\"stuck\""));
    }

    TEST_F(TelemetryFeedbackFormTest, AConsentWithdrawnWhileTheFormIsOpenIsSaidAndTheTextKept) {
        ASSERT_NO_FATAL_FAILURE(OpenForm());
        CoreManager::GetTelemetry().SetConsent(TelemetryConsent::Denied);
        Type("late");
        Emit(TelemetryFeedbackNames::send);
        EXPECT_TRUE(IsStatusShown("FeedbackFailed"));
        EXPECT_EQ(Typed(), "late");
    }

    TEST_F(TelemetryFeedbackFormTest, CancelClosesAndRecordsNothing) {
        ASSERT_NO_FATAL_FAILURE(OpenForm());
        Type("never mind");
        ASSERT_NO_FATAL_FAILURE(Click("FeedbackCancelButton"));
        Frame();

        EXPECT_FALSE(IsOpen());
        EXPECT_FALSE(IsShown());
        EXPECT_EQ(Typed(), "");
        Deliver();
        EXPECT_TRUE(FeedbackLine().empty());
        EXPECT_EQ(CountAttachments(), 0u);
    }

    TEST_F(TelemetryFeedbackFormTest, WithoutConsentTheFormDoesNotOpenAndSaysWhy) {
        CoreManager::GetTelemetry().SetConsent(TelemetryConsent::Denied);
        const LogRecorder log;
        Emit(TelemetryFeedbackNames::open);
        LogEvent::Flush();
        Frame();

        EXPECT_FALSE(IsOpen());
        EXPECT_FALSE(IsShown());
        EXPECT_EQ(_capturing->requests, 0);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"TelemetryFeedbackComponent", "does not open"}), 1u);
    }

    TEST_F(TelemetryFeedbackFormTest, ADisabledFormAndALeftSceneCloseIt) {
        TelemetryFeedbackComponent& form = Require(Require(FindNodeBelow(MainScene().GetRootNode(), "Feedback")).GetComponent<TelemetryFeedbackComponent>());
        ASSERT_NO_FATAL_FAILURE(OpenForm());
        form.SetEnabled(false);
        EXPECT_FALSE(IsOpen());
        EXPECT_FALSE(IsShown());
        form.SetEnabled(true);

        ASSERT_NO_FATAL_FAILURE(OpenForm());
        _manager->SetActiveScene("Other"_intern);
        Frame();
        EXPECT_FALSE(IsOpen());
        EXPECT_FALSE(IsShown());
    }

    TEST_F(TelemetryFeedbackFormTest, AnAnswerAfterTheFormIsClosedChangesNothing) {
        Emit(TelemetryFeedbackNames::open);
        Emit(TelemetryFeedbackNames::cancel);
        ASSERT_NO_FATAL_FAILURE(_capturing->Answer());
        Frame();
        EXPECT_FALSE(IsOpen());
        EXPECT_FALSE(IsShown());
    }

    TEST_F(TelemetryFeedbackFormTest, ABackendThatCannotCaptureShowsTheFormWithNoPicture) {
        const IntrusivePtr<RecordingRenderer> plain = New<RecordingRenderer>();
        plain->width = kOutputWidth;
        plain->height = kOutputHeight;
        _renderer = plain;
        CoreManager::GetRendererManager().SetRenderer(plain);

        Emit(TelemetryFeedbackNames::open);
        Frame();
        ASSERT_TRUE(IsShown());
        Type("no picture");
        Emit(TelemetryFeedbackNames::send);
        Deliver();
        EXPECT_TRUE(_host->sides.empty());
        EXPECT_EQ(CountAttachments(), 1u) << "the state alone";
    }

    TEST_F(TelemetryFeedbackFormTest, ATesterBuildOpensByTheChordAndByFourFingers) {
        if constexpr (!kTelemetryFeedbackShortcuts) {
            GTEST_SKIP() << "the shortcuts are of a build with asserts";
        }
        SDL_Event chord{};
        chord.type = SDL_EVENT_KEY_DOWN;
        chord.key.key = kTelemetryFeedbackKey;
        chord.key.mod = SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT;
        SDLEvents::SDLEventWrapper::Emit(chord);
        EXPECT_TRUE(IsOpen());
        Emit(TelemetryFeedbackNames::cancel);

        const auto finger = [](SDL_EventType type, SDL_FingerID id) {
            SDL_Event event{};
            event.type = type;
            event.tfinger.fingerID = id;
            SDLEvents::SDLEventWrapper::Emit(event);
        };
        for (SDL_FingerID id = 1; id < kTelemetryFeedbackFingers; ++id) {
            finger(SDL_EVENT_FINGER_DOWN, id);
        }
        EXPECT_FALSE(IsOpen()) << "three fingers are not enough";
        finger(SDL_EVENT_FINGER_DOWN, kTelemetryFeedbackFingers);
        EXPECT_TRUE(IsOpen());
    }

}  // namespace BECore::Tests

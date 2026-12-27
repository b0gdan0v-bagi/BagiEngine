// The consent screen (Telemetry/TelemetryConsentComponent.h, assets/ui/consent.ui.xml): a scene with it on a top layer asks the question
// for the channel of the engine, changes the answer and asks for deletion, and stands between the feedback button and its form.

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Telemetry/TelemetryConsentComponent.h>
#include <BECore/Telemetry/TelemetryFeedbackComponent.h>
#include <BECore/TelemetryTestSupport.h>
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
    <node name="Consent" layer="95"><components>
      <component type="TelemetryConsentComponent"/>
      <component type="UICanvasComponent" source="assets/ui/consent.ui.xml" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" modal="true" visible="false"/>
    </components></node>
    <node name="Feedback" layer="90"><components>
      <component type="TelemetryFeedbackComponent"/>
      <component type="UICanvasComponent" source="assets/ui/feedback.ui.xml" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" modal="true" visible="false"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes/></scene>
</scenes></SceneManager>)";

        // The drafts an app copies into its table: the longest words the screen has to hold
        constexpr StringView kStrings = R"(<UIStrings default="en">
  <language id="en">
    <string key="consent.title" text="Help improve the game"/>
    <string key="consent.text" text="If you agree, the game sends its makers: crash reports, when and how long you play, how fast it runs, your screen size and language, and what happens in the game. A message you send yourself also carries a screenshot, the last log lines and the state of the game. No name, e-mail or contacts are sent: only a random number of this installation. The data is kept for 90 days and is used only to fix and improve the game. You can change your answer or ask to delete your data in the settings."/>
    <string key="consent.allow" text="Allow"/>
    <string key="consent.decline" text="No, thanks"/>
    <string key="consent.send" text="Send reports"/>
    <string key="consent.delete" text="Delete my data"/>
    <string key="consent.deleted" text="The request to delete your data will be sent."/>
    <string key="consent.close" text="Close"/>
  </language>
  <language id="ru">
    <string key="consent.title" text="Помогите сделать игру лучше"/>
    <string key="consent.text" text="Если вы согласны, игра будет отправлять разработчикам: отчёты о сбоях, когда и сколько вы играете, как быстро она работает, размер экрана и язык, и что происходит в игре. Сообщение, которое вы отправляете сами, несёт ещё снимок экрана, последние строки журнала и состояние игры. Имя, почта и контакты не отправляются: только случайный номер этой установки. Данные хранятся 90 дней и нужны только для того, чтобы исправлять и улучшать игру. Ответ можно изменить, а удаление своих данных запросить в настройках."/>
    <string key="consent.allow" text="Разрешить"/>
    <string key="consent.decline" text="Нет, спасибо"/>
    <string key="consent.send" text="Отправлять отчёты"/>
    <string key="consent.delete" text="Удалить мои данные"/>
    <string key="consent.deleted" text="Запрос на удаление ваших данных будет отправлен."/>
    <string key="consent.close" text="Закрыть"/>
  </language>
</UIStrings>)";

        /// Tells whether the question was on screen when the feedback asked for its picture
        class CapturingRenderer final : public RecordingRenderer {
        public:
            void RequestCapture(CaptureCallback callback) override {
                ++requests;
                questionShown = consent != nullptr && consent->_visible;
                callback(PixelBuffer{.width = 2, .height = 2, .rgba = Vector<uint8_t>(16, uint8_t{255})});
            }

            const UICanvasComponent* consent = nullptr;
            int requests = 0;
            bool questionShown = false;
        };

        TelemetryTestClock& ConsentClock() {
            static TelemetryTestClock clock;  // the channel is the engine's and outlives the test
            return clock;
        }

        class TelemetryConsentTest : public UISceneFixture {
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
                telemetry.Open(MakeTelemetryOptions(ConsentClock()));
                _transport = &SetFakeTransport(telemetry);

                ASSERT_NO_FATAL_FAILURE(LoadScene(kScene));
                EngineEnvironment::UseSceneManager(_manager);
                _manager->SetActiveScene("Main"_intern);
                _capturing->consent = _canvas.Get();
            }

            void TearDown() override {
                Telemetry& telemetry = CoreManager::GetTelemetry();
                telemetry.Close();
                telemetry.SetTransport(nullptr);
                telemetry.SetSuppressed(false);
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

            static Telemetry& Channel() {
                return CoreManager::GetTelemetry();
            }

            bool IsShown() const {
                return _canvas->_visible;
            }

            /// The screen shows and offers the two answers, not the switch
            bool IsAsking() const {
                return IsShown() && El("ConsentQuestionButtons").style.visible && !El("ConsentToggle").style.visible;
            }

            bool IsInSettings() const {
                return IsShown() && !El("ConsentQuestionButtons").style.visible && El("ConsentToggle").style.visible;
            }

            TelemetryFeedbackComponent& Form() const {
                SceneNode& root = Require(_manager->GetSceneByName("Main"_intern)).GetRootNode();
                return Require(Require(FindNodeBelow(root, "Feedback")).GetComponent<TelemetryFeedbackComponent>());
            }

            static StringView Variable() {
                return CoreManager::GetUIVars().Get(TelemetryConsentNames::variable);
            }

            void Click(const char* name) {
                const Rect rect = El(name).rect;
                const float x = rect.x + rect.w * 0.5f;
                const float y = rect.y + rect.h * 0.5f;
                EXPECT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true))) << name;
                CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
                Frame();
            }

            IntrusivePtr<CapturingRenderer> _capturing;
            FakeTelemetryTransport* _transport = nullptr;
        };

    }  // namespace

    TEST_F(TelemetryConsentTest, TheShippedScreenFitsTheMatrixInEveryLanguage) {
        UICanvasLayout& layout = _canvas->GetLayout();
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        options.reportCutText = true;
        // The question, the settings, and the settings after a deletion request
        const Vector<Vector<const char*>> showings{
            {"ConsentTitle", "ConsentText", "ConsentQuestionButtons"}, {"ConsentText", "ConsentToggle", "ConsentSettingsButtons"}, {"ConsentDeleted", "ConsentToggle", "ConsentSettingsButtons"}};
        for (const Vector<const char*>& showing : showings) {
            SCOPED_TRACE(showing.front());
            for (const char* name : {"ConsentTitle", "ConsentText", "ConsentDeleted", "ConsentToggle", "ConsentQuestionButtons", "ConsentSettingsButtons"}) {
                El(name).style.visible = false;
            }
            for (const char* name : showing) {
                El(name).style.visible = true;
            }
            _canvas->Invalidate();
            _canvas->UpdateLayout(kOutputWidth, kOutputHeight);
            ForEachLanguage([&](PoolString language) {
                SCOPED_TRACE(language.ToStringView().data());
                const Vector<UIMatrixFailure> failures = ValidateOnMatrix(layout, options);
                EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
            });
        }
    }

    TEST_F(TelemetryConsentTest, TheQuestionIsOnScreenOnlyUntilThereIsAnAnswer) {
        Frame();
        EXPECT_TRUE(IsAsking());
        Channel().SetConsent(TelemetryConsent::Denied);
        Frame();
        EXPECT_FALSE(IsShown());

        Channel().Close();
        Frame();
        EXPECT_FALSE(IsShown()) << "a closed channel asks nothing";
        Channel().SetSuppressed(true);
        Channel().Open(MakeTelemetryOptions(ConsentClock()));
        Frame();
        EXPECT_FALSE(IsShown()) << "a suppressed run asks nothing";
        Emit(TelemetryConsentNames::privacy);
        Frame();
        EXPECT_FALSE(IsShown());
    }

    TEST_F(TelemetryConsentTest, AllowGrants) {
        Frame();
        ASSERT_NO_FATAL_FAILURE(Click("ConsentAllowButton"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Granted);
        EXPECT_FALSE(IsShown());
        EXPECT_EQ(Variable(), "on");
        EXPECT_FALSE(Form().IsOpen()) << "no feedback was asked for";
    }

    TEST_F(TelemetryConsentTest, DeclineRecordsTheNo) {
        Frame();
        ASSERT_NO_FATAL_FAILURE(Click("ConsentDeclineButton"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Denied);
        EXPECT_FALSE(IsShown());
        EXPECT_EQ(Variable(), "off");
    }

    TEST_F(TelemetryConsentTest, TheSwitchOfTheSettingsChangesTheAnswerBothWays) {
        Channel().SetConsent(TelemetryConsent::Granted);
        Emit(TelemetryConsentNames::privacy);
        Frame();
        ASSERT_TRUE(IsInSettings());

        ASSERT_NO_FATAL_FAILURE(Click("ConsentToggle"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Denied);
        Frame();
        EXPECT_EQ(Variable(), "off");
        EXPECT_TRUE(IsInSettings()) << "a no from the settings stays there";

        ASSERT_NO_FATAL_FAILURE(Click("ConsentToggle"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Granted);

        ASSERT_NO_FATAL_FAILURE(Click("ConsentCloseButton"));
        EXPECT_FALSE(IsShown());
    }

    TEST_F(TelemetryConsentTest, DeleteAsksForDeletionAndSaysSo) {
        Channel().SetConsent(TelemetryConsent::Granted);
        Emit(TelemetryConsentNames::privacy);
        Frame();
        EXPECT_FALSE(El("ConsentDeleted").style.visible);

        ASSERT_NO_FATAL_FAILURE(Click("ConsentDeleteButton"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Denied);
        EXPECT_TRUE(IsInSettings());
        EXPECT_TRUE(El("ConsentDeleted").style.visible);
        EXPECT_TRUE(El("ConsentDeleteButton").IsDisabled()) << "there is no id left to ask for";

        Channel().Update(ConsentClock().now);
        ASSERT_EQ(_transport->posts.size(), 1u);
        EXPECT_EQ(_transport->posts[0].kind, TelemetryPieceKind::Forget);

        ASSERT_NO_FATAL_FAILURE(Click("ConsentCloseButton"));
        Emit(TelemetryConsentNames::privacy);
        Frame();
        EXPECT_FALSE(El("ConsentDeleted").style.visible) << "said once, in the showing that asked";
    }

    TEST_F(TelemetryConsentTest, ADeletionAskedByAnAppsOwnScreenIsSaidToo) {
        Channel().SetConsent(TelemetryConsent::Granted);
        Frame();
        Emit(TelemetryConsentNames::deleteData);
        Frame();
        EXPECT_TRUE(IsInSettings());
        EXPECT_TRUE(El("ConsentDeleted").style.visible);
    }

    TEST_F(TelemetryConsentTest, TheFeedbackButtonAsksAndAllowOpensTheFormWithoutTheQuestionInItsPicture) {
        Channel().SetConsent(TelemetryConsent::Denied);
        Frame();
        Emit(TelemetryFeedbackNames::open);
        Frame();
        ASSERT_TRUE(IsAsking()) << "an earlier no is asked again";
        EXPECT_EQ(_capturing->requests, 0);

        ASSERT_NO_FATAL_FAILURE(Click("ConsentAllowButton"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Granted);
        EXPECT_EQ(_capturing->requests, 1);
        EXPECT_FALSE(_capturing->questionShown);
        EXPECT_FALSE(IsShown());
        EXPECT_TRUE(Form().IsOpen());
    }

    TEST_F(TelemetryConsentTest, DeclineAfterTheFeedbackButtonOpensNothing) {
        Channel().SetConsent(TelemetryConsent::Denied);
        Frame();
        Emit(TelemetryFeedbackNames::open);
        Frame();
        ASSERT_NO_FATAL_FAILURE(Click("ConsentDeclineButton"));
        EXPECT_EQ(Channel().GetConsent(), TelemetryConsent::Denied);
        EXPECT_FALSE(IsShown());
        EXPECT_FALSE(Form().IsOpen());
        EXPECT_EQ(_capturing->requests, 0);
    }

    TEST_F(TelemetryConsentTest, ALeftSceneAndADisabledComponentCloseTheSettings) {
        SceneNode& root = Require(_manager->GetSceneByName("Main"_intern)).GetRootNode();
        TelemetryConsentComponent& consent = Require(Require(FindNodeBelow(root, "Consent")).GetComponent<TelemetryConsentComponent>());
        Channel().SetConsent(TelemetryConsent::Granted);
        Emit(TelemetryConsentNames::privacy);
        Frame();
        ASSERT_TRUE(IsShown());
        consent.SetEnabled(false);
        EXPECT_FALSE(IsShown());
        consent.SetEnabled(true);
        Frame();
        EXPECT_FALSE(IsShown());

        Emit(TelemetryConsentNames::privacy);
        Frame();
        ASSERT_TRUE(IsShown());
        _manager->SetActiveScene("Other"_intern);
        Frame();
        _manager->SetActiveScene("Main"_intern);
        Frame();
        EXPECT_FALSE(IsShown());
    }

}  // namespace BECore::Tests

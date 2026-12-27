// The feedback form and the consent screen in BagiDemo: the catalog offers them with words in every language, --telemetry alone opens the
// channel, and the question grants

#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryConsentComponent.h>
#include <BECore/Telemetry/TelemetryFeedbackComponent.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/InputEvents.h>
#include <Events/RenderEvents.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        class DemoFeedbackTest : public DemoSceneFixture {
        protected:
            void SetUp() override {
                const auto arguments = CoreManager::GetCommandLine().GetArguments();
                _arguments.assign(arguments.begin(), arguments.end());
                auto strings = XmlConfig::Create();
                const Path file = DemoRoot() / "config" / "UIStrings.xml";
                ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
                ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());
            }

            void TearDown() override {
                DemoSceneFixture::TearDown();
                CoreManager::GetTelemetry().Close();
                CoreManager::GetUIStrings().Clear();
                CoreManager::GetCommandLine().Set({_arguments.data(), _arguments.size()});
            }

            /// Every `{#key}` that @p element and what it holds show
            static void CollectKeys(const UIElement& element, Vector<String>& keys) {
                const auto add = [&keys](StringView text) {
                    for (auto reference = UIStrings::FindReference(text); reference; reference = UIStrings::FindReference(text, reference->end)) {
                        keys.emplace_back(reference->key.data(), reference->key.size());
                    }
                };
                if (const auto* label = element.GetComponent<UITextComponent>()) {
                    add(label->text);
                }
                if (const auto* field = element.GetComponent<UITextFieldComponent>()) {
                    add(field->placeholder);
                }
                for (const auto& child : element.children) {
                    CollectKeys(*child, keys);
                }
            }

            Vector<String> _arguments;
        };

    }  // namespace

    TEST_F(DemoFeedbackTest, TheScreensAndTheirButtonsHaveTheirOwnWordsInEveryLanguage) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        Vector<String> keys;
        ASSERT_NO_FATAL_FAILURE(CollectKeys(Component<UICanvasComponent>("Feedback").GetRoot(), keys));
        CollectKeys(Element("FeedbackButton"), keys);
        CollectKeys(Component<UICanvasComponent>("Consent").GetRoot(), keys);
        CollectKeys(Element("PrivacyButton"), keys);
        ASSERT_FALSE(keys.empty());

        UIStrings& strings = CoreManager::GetUIStrings();
        strings.SetDefaultLanguage("none"_intern);  // no fallback: a language is asked for its own words
        const Vector<PoolString> languages = strings.GetLanguages();
        ASSERT_GE(languages.size(), 2u);
        for (const PoolString language : languages) {
            ASSERT_TRUE(strings.SetLanguage(language));
            for (const String& key : keys) {
                EXPECT_TRUE(strings.Find(key).has_value()) << language.ToStringView().data() << ": " << key.c_str();
            }
        }
    }

    TEST_F(DemoFeedbackTest, WithoutTheFlagTheChannelStaysClosed) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        EXPECT_FALSE(CoreManager::GetTelemetry().IsOpen());
    }

    TEST_F(DemoFeedbackTest, WithTheFlagTheButtonsFormLeavesPiecesInTheFolder) {
        const BECore::Tests::TestTempFolder folder("bagi_demo_feedback");
        const Vector<String> flag{Format("{}={}", DemoNames::telemetryFlag, folder.PathOf("save").c_str())};
        CoreManager::GetCommandLine().Set({flag.data(), flag.size()});
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        ASSERT_TRUE(CoreManager::GetTelemetry().IsOpen());
        ASSERT_FALSE(CoreManager::GetTelemetry().CanTakeFeedback()) << "the flag is no consent";
        RenderEvents::NewFrameEvent::Emit();
        Draw();
        EXPECT_TRUE(Component<UICanvasComponent>("Consent")._visible) << "the question";
        InputEvents::ActionEvent::Emit(TelemetryConsentNames::allow, PoolString{});
        Draw();
        EXPECT_FALSE(Component<UICanvasComponent>("Consent")._visible);

        ASSERT_NO_FATAL_FAILURE(Click("FeedbackButton"));
        // The recording renderer captures nothing and says so at once
        RenderEvents::NewFrameEvent::Emit();
        Draw();
        EXPECT_TRUE(Component<UICanvasComponent>("Feedback")._visible);
        CoreManager::GetUIVars().Set(TelemetryFeedbackNames::textVariable, "hello");
        InputEvents::ActionEvent::Emit(TelemetryFeedbackNames::send, PoolString{});
        EXPECT_FALSE(CoreManager::GetTelemetry().GetSealedPieces().empty());
        EXPECT_TRUE(BECore::Tests::PathExists(folder.PathOf("save/telemetry/state.json")));

        InputEvents::ActionEvent::Emit(TelemetryFeedbackNames::cancel, PoolString{});
        Draw();
        ASSERT_NO_FATAL_FAILURE(Click("PrivacyButton"));
        Draw();
        EXPECT_TRUE(Component<UICanvasComponent>("Consent")._visible) << "the privacy screen";
    }

}  // namespace BECore::Demo::Tests

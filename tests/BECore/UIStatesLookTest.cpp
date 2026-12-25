#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UIInputClicker.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /*
     * What a named state draws and how it eases there: on the manual clock, with a `stateDuration` of 1 s, so `QuadOut` is three quarters of the way at half the time.
     */

    namespace {

        // Every element the variant names: Card holds a caption, a picture and a text field; Snap never eases; Toast is shown by the state
        constexpr const char* kLookXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Card" x="10" y="10" width="300" height="100" color="40,40,40,255" stateDuration="1">
            <children>
              <element type="UIElement" name="Cap" x="0" y="0" width="140" height="60" fontSize="24" stateDuration="1">
                <components><component type="UITextComponent" text="Go" textColor="100,100,100,255" align="Center" verticalAlign="Center"/></components>
              </element>
              <element type="UIElement" name="Icon" x="150" y="0" width="40" height="40" stateDuration="1">
                <components><component type="UIImageComponent" tint="100,100,100,255"/></components>
              </element>
              <element type="UIElement" name="Field" x="0" y="60" width="200" height="40" fontSize="20" stateDuration="1">
                <components><component type="UITextFieldComponent" placeholder="Name" textColor="100,100,100,255"/></components>
              </element>
            </children>
          </element>
          <element type="UIElement" name="Btn" x="10" y="150" width="200" height="60" color="40,40,40,255" stateDuration="1">
            <components><component type="UIInputClicker" action="Go"/></components>
          </element>
          <element type="UIElement" name="Snap" x="10" y="230" width="200" height="60" color="40,40,40,255" stateDuration="0"/>
          <element type="UIDropdown" name="Pick" x="300" y="150" width="180" height="56" color="40,40,40,255" stateDuration="1">
            <components><component type="UITextComponent" text="Pick one" textColor="100,100,100,255" verticalAlign="Center" wrap="false"/></components>
          </element>
          <element type="UIElement" name="Toast" x="10" y="400" width="200" height="60" color="40,40,40,255" visible="false" stateDuration="1">
            <components><component type="UITransitionComponent" duration="1"/></components>
          </element>
        </elements>
        <variants>
          <variant when="state:hinted"><overrides>
            <set element="Card" color="120,120,120,255" opacity="0.5"/>
            <set element="Cap" textColor="200,200,200,255"/>
            <set element="Icon" tint="200,200,200,255"/>
            <set element="Field" textColor="200,200,200,255"/>
            <set element="Btn" color="120,120,120,255"/>
            <set element="Snap" color="120,120,120,255"/>
            <set element="Pick" textColor="200,200,200,255"/>
            <set element="Toast" visible="true" color="120,120,120,255"/>
          </overrides></variant>
        </variants>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr double kStep = 0.25;
        constexpr float kEpsilon = 1e-3f;
        constexpr uint32_t kPictureSide = 32;

    }  // namespace

    class UIStatesLookTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();

            ASSERT_NO_FATAL_FAILURE(LoadScene(kLookXml));
            _manager->SetActiveScene("Main"_intern);

            const Vector<uint8_t> pixels(static_cast<size_t>(kPictureSide) * kPictureSide * 4, 200);
            _texture = _renderer->CreateTexture(pixels.data(), kPictureSide, kPictureSide);
            UseCanvas("Hud"_intern);
            Require(El("Icon").GetComponent<UIImageComponent>()).GetSprite().SetTexture(_texture);
        }

        void TearDown() override {
            CoreManager::GetTime().Reset();
            _texture.Reset();
            UISceneFixture::TearDown();
        }

        void Frame() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }

        /// Lets @p seconds of game time pass, one frame at every quarter second, and leaves the calls of the last frame
        void Wait(double seconds) {
            for (double passed = 0.0; passed < seconds - 1e-9; passed += kStep) {
                CoreManager::GetTime().Advance(kStep);
                Frame();
            }
        }

        /// Turns `hinted` of the element on or off and draws at the same game time
        void Hint(const char* element, bool on) {
            El(element).SetState("hinted"_intern, on);
            Frame();
        }

        /// The fill of the box of @p element in the last frame; no colour when there is none
        Color Fill(const char* element) const {
            const Rect& rect = El(element).rect;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Rect && std::abs(call.rect.x - rect.x) < kEpsilon && std::abs(call.rect.y - rect.y) < kEpsilon && std::abs(call.rect.w - rect.w) < kEpsilon) {
                    return call.color;
                }
            }
            return {0, 0, 0, 0};
        }

        /// The red channel of the last draw inside @p element that @p matches; -1 when there is none
        template <typename TMatches>
        int LastRed(const char* element, TMatches&& matches) const {
            const Rect& rect = El(element).rect;
            int found = -1;
            for (const DrawCall& call : _renderer->calls) {
                if (RectInside(call.rect, rect) && matches(call)) {
                    found = call.color.r;
                }
            }
            return found;
        }

        int Text(const char* element) const {
            return LastRed(element, [this](const DrawCall& call) { return call.kind == DrawKind::Texture && call.texture != _texture.Get(); });
        }

        int Picture() const {
            return LastRed("Icon", [this](const DrawCall& call) { return call.kind == DrawKind::Texture && call.texture == _texture.Get(); });
        }

        /// The strips of the dropdown's arrow are the rects narrower than its box
        int Arrow() const {
            const float width = El("Pick").rect.w;
            return LastRed("Pick", [width](const DrawCall& call) { return call.kind == DrawKind::Rect && call.rect.w < width * 0.5f; });
        }

        IntrusivePtr<ITexture> _texture;
    };

    TEST_F(UIStatesLookTest, BoxTextPictureAndOpacityEaseToTheStateAndBack) {
        Frame();
        ASSERT_EQ(Fill("Card").r, 40);
        ASSERT_EQ(Text("Cap"), 100);
        ASSERT_EQ(Text("Field"), 100);
        ASSERT_EQ(Picture(), 100);

        Hint("Card", true);
        EXPECT_EQ(Fill("Card").r, 40) << "the change starts from what was shown";
        EXPECT_EQ(Fill("Card").a, 255);

        Wait(0.5);
        EXPECT_EQ(Fill("Card").r, 100);
        EXPECT_NEAR(Fill("Card").a, 159, 1) << "opacity 0.625";
        EXPECT_EQ(Text("Cap"), 175);
        EXPECT_EQ(Text("Field"), 175);
        EXPECT_EQ(Picture(), 175);

        Wait(0.75);
        EXPECT_EQ(Fill("Card").r, 120);
        EXPECT_NEAR(Fill("Card").a, 127, 1);
        EXPECT_EQ(Text("Cap"), 200);
        EXPECT_EQ(Text("Field"), 200);
        EXPECT_EQ(Picture(), 200);

        Hint("Card", false);
        Wait(0.5);
        EXPECT_EQ(Fill("Card").r, 60);
        EXPECT_EQ(Text("Cap"), 125);
        EXPECT_EQ(Picture(), 125);

        Wait(0.75);
        EXPECT_EQ(Fill("Card").r, 40);
        EXPECT_EQ(Fill("Card").a, 255);
        EXPECT_EQ(Text("Cap"), 100);
        EXPECT_EQ(Text("Field"), 100);
        EXPECT_EQ(Picture(), 100);
    }

    TEST_F(UIStatesLookTest, AStateThatIsOnAtTheFirstDrawDoesNotEaseIn) {
        El("Card").SetState("hinted"_intern, true);
        Frame();

        EXPECT_EQ(Fill("Card").r, 120);
        EXPECT_NEAR(Fill("Card").a, 127, 1);
        EXPECT_EQ(Text("Cap"), 200);
        EXPECT_EQ(Picture(), 200);
    }

    TEST_F(UIStatesLookTest, ADurationOfZeroSnaps) {
        Frame();

        Hint("Snap", true);

        EXPECT_EQ(Fill("Snap").r, 120);
    }

    TEST_F(UIStatesLookTest, DisabledIsDerivedOverTheStateColour) {
        Require(El("Btn").GetComponent<UIInputClicker>()).disabled = true;
        Frame();

        Hint("Btn", true);
        Wait(1.25);

        EXPECT_EQ(Fill("Btn").r, 120);
        EXPECT_NEAR(Fill("Btn").a, 255 * kDisabledAlpha, 1);
    }

    TEST_F(UIStatesLookTest, TheArrowOfADropdownFollowsTheTextColour) {
        Frame();
        ASSERT_EQ(Arrow(), 100);

        Hint("Pick", true);
        Wait(0.5);
        EXPECT_EQ(Arrow(), 175);
        Wait(0.75);
        EXPECT_EQ(Arrow(), 200);
    }

    TEST_F(UIStatesLookTest, AShownAndAHiddenElementFadeWithTheirColours) {
        Frame();
        ASSERT_EQ(Fill("Toast").a, 0) << "not drawn";

        Hint("Toast", true);
        Wait(0.5);
        EXPECT_EQ(Fill("Toast").r, 120) << "it was not drawn before, so it comes in its state's colour";
        EXPECT_GT(Fill("Toast").a, 0);
        EXPECT_LT(Fill("Toast").a, 255);
        Wait(0.75);
        ASSERT_EQ(Fill("Toast").a, 255);

        Hint("Toast", false);
        Wait(0.5);
        EXPECT_EQ(Fill("Toast").r, 60) << "on its way out the colour goes back";
        EXPECT_GT(Fill("Toast").a, 0);
        EXPECT_LT(Fill("Toast").a, 255);
        Wait(0.75);
        EXPECT_EQ(Fill("Toast").a, 0);
    }

}  // namespace BECore::Tests

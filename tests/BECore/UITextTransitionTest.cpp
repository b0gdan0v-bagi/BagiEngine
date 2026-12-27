#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UITextPainter.h>
#include <BECore/UI/UITransition.h>
#include <BECore/UI/UIVars.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // The UI's text while a show / hide transition scales it (Text/CLAUDE.md, "Sizes and pixels")

    namespace {

        constexpr Vec2 kPivot{100.0f, 40.0f};
        /// A resting glyph is snapped to a pixel, a stretched text by its origin alone
        constexpr float kSnap = 1.5f;
        constexpr float kSizeTolerance = 0.01f;
        constexpr float kProgress[] = {0.0f, 0.1f, 0.35f, 0.5f, 0.8f, 0.97f, 1.0f, 1.1f};
        constexpr double kStep = 0.125;

        // A canvas and an element of it, both growing from a part of their size, around one of each text owner
        constexpr const char* kXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" transitionDuration="1" transitionEase="Linear" transitionScaleFrom="0.4">
        <elements>
          <element type="UIElement" name="Group" x="50" y="50" width="600" height="500">
            <components><component type="UITransitionComponent" duration="1" ease="Linear" scaleFrom="0.3"/></components>
            <children>
              <element type="UIElement" name="Title" x="0" y="0" width="300" height="50">
                <components><component type="UITextComponent" text="Score" fontSize="31"/></components>
              </element>
              <element type="UIElement" name="Menu" x="320" y="0" width="100" height="50" color="0,0,100,255">
                <components><component type="UIBadgeComponent" bind="badge" kind="Count"/></components>
              </element>
              <element type="UIElement" name="Input" x="0" y="60" width="300" height="50">
                <components><component type="UITextFieldComponent" bind="typed"/></components>
              </element>
              <element type="UIElement" name="Chart" x="0" y="130" width="400" height="300">
                <components>
                  <component type="UIChartComponent" xTitle="Time" yTitle="Foxes">
                    <series><item data="foxes" label="Foxes" color="200,10,10,255"/></series>
                  </component>
                </components>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UITextTransitionTest : public UISceneFixture {
    protected:
        void TearDown() override {
            CoreManager::GetTime().Reset();
            UISceneFixture::TearDown();
        }

        static ViewTransform At(const ViewTransform& view, float progress, float scaleFrom = 0.5f) {
            UITransitionSpec spec;
            spec.fade = false;
            spec.scaleFrom = scaleFrom;
            return UITransition::Compose(view, kPivot, UITransition::Evaluate(spec, progress));
        }

        void Draw(UITextPainter& painter, const UITextParams& params, const ViewTransform& view) {
            _renderer->SetViewTransform(view);
            _renderer->ClearCalls();
            painter.Draw(*_renderer, params, {0.0f, 0.0f, 200.0f, 80.0f}, Color{255, 255, 255, 255}, Color{255, 255, 255, 255});
        }

        Vector<Rect> Quads() const {
            Vector<Rect> quads;
            for (const DrawCall& call : _renderer->calls) {
                quads.push_back(call.rect);
            }
            return quads;
        }

        static UITextParams Params(bool literal) {
            UITextParams params;
            params.text = StringView("Score 1234");
            params.fontSize = 19.0f;
            params.literal = literal;
            return params;
        }

        static size_t AtlasCount() {
            return CoreManager::GetFontAtlasLibrary().GetAtlasCount();
        }

        /// The atlases are those of @p expected after every frame of a whole run
        void ExpectNoAtlasOverARun(size_t expected) {
            for (double passed = 0.0; passed < 1.0 + kStep; passed += kStep) {
                CoreManager::GetTime().Advance(kStep);
                _manager->DrawAll();
                ASSERT_EQ(AtlasCount(), expected) << "after " << passed << " s";
            }
        }

        void ExpectStretched(bool literal, bool measured) {
            SCOPED_TRACE(literal ? "literal" : measured ? "measured" : "plain");
            CoreManager::GetFontAtlasLibrary().Clear();
            const ViewTransform rest{1.5f, 10.0f, 20.0f};
            const UITextParams params = Params(literal);
            UITextPainter painter;
            if (measured) {
                ASSERT_GT(painter.Measure(params, 200.0f, rest.RestScale()).x, 0.0f);
            }
            Draw(painter, params, rest);
            const Vector<Rect> resting = Quads();
            ASSERT_FALSE(resting.empty());
            const uint32_t layouts = painter.GetLayoutCount();

            for (const float progress : kProgress) {
                SCOPED_TRACE(progress);
                const ViewTransform view = At(rest, progress);
                if (measured) {
                    ASSERT_GT(painter.Measure(params, 200.0f, view.RestScale()).x, 0.0f);
                }
                Draw(painter, params, view);

                EXPECT_EQ(painter.GetLayoutCount(), layouts);
                EXPECT_EQ(AtlasCount(), 1u);
                const Vector<Rect> quads = Quads();
                ASSERT_EQ(quads.size(), resting.size());
                const float stretch = view.scale / rest.scale;
                for (size_t i = 0; i < quads.size(); ++i) {
                    const float x = view.offsetX + (resting[i].x - rest.offsetX) * stretch;
                    const float y = view.offsetY + (resting[i].y - rest.offsetY) * stretch;
                    EXPECT_NEAR(quads[i].x, x, kSnap);
                    EXPECT_NEAR(quads[i].y, y, kSnap);
                    EXPECT_NEAR(quads[i].w, resting[i].w * stretch, kSizeTolerance);
                    EXPECT_NEAR(quads[i].h, resting[i].h * stretch, kSizeTolerance);
                }
            }
        }
    };

    TEST_F(UITextTransitionTest, AScaledTransitionStretchesTheRestingText) {
        ExpectStretched(false, false);
        ExpectStretched(true, false);
        ExpectStretched(false, true);
    }

    TEST_F(UITextTransitionTest, AHiddenEndOfScaleZeroMakesNoSizeOfItsOwn) {
        UITextPainter painter;
        Draw(painter, Params(false), At(ViewTransform{1.5f}, 0.0f, 0.0f));
        const uint32_t layouts = painter.GetLayoutCount();

        Draw(painter, Params(false), ViewTransform{1.5f});

        EXPECT_EQ(painter.GetLayoutCount(), layouts);
        EXPECT_EQ(AtlasCount(), 1u);
    }

    TEST_F(UITextTransitionTest, ACameraZoomUnderATransitionStepsAsItDoesAlone) {
        const ViewTransform fit{1080.0f / 700.0f};
        const ViewTransform zoomed = fit.Compose(ViewTransform::Camera(0.0f, 0.0f, 1.07f, 0.0f, 0.0f));
        const ViewTransform moving = At(zoomed, 0.3f);
        EXPECT_EQ(moving.RasterScale(), zoomed.RasterScale());
        // A transform composed onto a moving one keeps the resting scale apart too
        EXPECT_FLOAT_EQ(At(fit, 0.3f).Compose(ViewTransform::Camera(0.0f, 0.0f, 1.07f, 0.0f, 0.0f)).RasterScale(), zoomed.RasterScale());

        UITextPainter painter;
        Draw(painter, Params(false), zoomed);
        const uint32_t layouts = painter.GetLayoutCount();
        Draw(painter, Params(false), moving);

        EXPECT_EQ(painter.GetLayoutCount(), layouts);
        EXPECT_EQ(AtlasCount(), 1u);
    }

    TEST_F(UITextTransitionTest, TheTextsOfAScreenMakeNoAtlasWhileItShowsAndHides) {
        CoreManager::GetTime().Reset();
        CoreManager::GetUIVars().Set("badge"_intern, 7);
        CoreManager::GetUIVars().Set("typed"_intern, "typed text");
        ASSERT_EQ(CoreManager::GetUIChartData().Add("foxes"_intern, 0.0, 1.0), UIChartResult::Ok);
        ASSERT_EQ(CoreManager::GetUIChartData().Add("foxes"_intern, 10.0, 5.0), UIChartResult::Ok);
        ASSERT_NO_FATAL_FAILURE(LoadScene(kXml));
        ASSERT_TRUE(_canvas);
        _manager->SetActiveScene("Main"_intern);
        _manager->DrawAll();
        const size_t resting = AtlasCount();
        ASSERT_GT(resting, 1u);
        Scene& scene = *_manager->GetSceneByName("Main"_intern);

        for (const bool visible : {false, true}) {
            ASSERT_TRUE(_canvas->SetElementVisible("Group"_intern, visible));
            ExpectNoAtlasOverARun(resting);
        }
        for (const bool visible : {false, true}) {
            ASSERT_TRUE(UICanvasComponent::SetVisibleByName(scene, "Hud"_intern, visible));
            ExpectNoAtlasOverARun(resting);
        }
    }

}  // namespace BECore::Tests

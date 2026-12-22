#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <Common/Printers.h>
#include <Common/UITestSupport.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Two buttons on a Screen canvas in window pixels: Heroes (100, 100, 100 x 50) with a red dot and a child that reaches its top right corner, Menu (300, 100, 100 x 50)
        // with a count of everything under `badge`
        constexpr const char* kBadgeXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Heroes" x="100" y="100" width="100" height="50" color="0,0,100,255">
            <components><component type="UIInputClicker" action="OpenHeroes"/><component type="UIBadgeComponent" bind="badge.heroes"/></components>
            <children><element type="UIElement" name="Art" x="60" y="0" width="40" height="50" color="0,100,0,255"/></children>
          </element>
          <element type="UIElement" name="Menu" x="300" y="100" width="100" height="50" color="0,0,101,255">
            <components><component type="UIBadgeComponent" bind="badge" kind="Count" color="201,2,3,255" textColor="4,5,6,255"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr unsigned char kDotRed = 220;  // the default colour of a badge
        constexpr unsigned char kPillRed = 201;
        constexpr unsigned char kCountTextRed = 4;
        constexpr float kEdge = 2.0f;  // the feathered edge of a round box

    }  // namespace

    class UIBadgeTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kBadgeXml));
            ASSERT_TRUE(_canvas);
        }

        void Set(PoolString name, int value) {
            CoreManager::GetUIVars().Set(name, value);
            Draw();
        }

        /// The first draw whose colour has this red channel, none when nothing was drawn in it
        const DrawCall* Drawn(unsigned char red) const {
            for (const DrawCall& call : _renderer->calls) {
                if (call.color.r == red) {
                    return &call;
                }
            }
            return nullptr;
        }

        size_t CountDrawn(unsigned char red) const {
            return static_cast<size_t>(std::count_if(_renderer->calls.begin(), _renderer->calls.end(), [red](const DrawCall& call) { return call.color.r == red; }));
        }

        static void ExpectAround(const DrawCall* call, float centreX, float centreY, float width, float height) {
            ASSERT_NE(call, nullptr);
            EXPECT_NEAR(call->rect.x + call->rect.w * 0.5f, centreX, kEdge);
            EXPECT_NEAR(call->rect.y + call->rect.h * 0.5f, centreY, kEdge);
            EXPECT_NEAR(call->rect.w, width, 2.0f * kEdge);
            EXPECT_NEAR(call->rect.h, height, 2.0f * kEdge);
        }
    };

    TEST_F(UIBadgeTest, ACountSetDeepShowsOnEveryBadgeOfAPrefixUntilItIsCleared) {
        Draw();
        EXPECT_EQ(Drawn(kDotRed), nullptr);
        EXPECT_EQ(Drawn(kPillRed), nullptr);

        Set("badge.heroes.warrior.new"_intern, 1);
        EXPECT_NE(Drawn(kDotRed), nullptr);
        EXPECT_NE(Drawn(kPillRed), nullptr);

        Set("badge.heroes.warrior.new"_intern, 0);
        EXPECT_EQ(Drawn(kDotRed), nullptr);
        EXPECT_EQ(Drawn(kPillRed), nullptr);

        Set("badge.shop"_intern, 2);
        EXPECT_EQ(Drawn(kDotRed), nullptr) << "not under badge.heroes";
        EXPECT_NE(Drawn(kPillRed), nullptr);

        ASSERT_TRUE(CoreManager::GetUIVars().Remove("badge.shop"_intern));
        Draw();
        EXPECT_EQ(Drawn(kPillRed), nullptr);
    }

    TEST_F(UIBadgeTest, TheDotSitsOnTheTopRightCornerOverTheChildren) {
        Set("badge.heroes"_intern, 1);

        ExpectAround(Drawn(kDotRed), 200.0f, 100.0f, UIBadgeComponent::kDotSize, UIBadgeComponent::kDotSize);
        const DrawCall* art = nullptr;
        for (const DrawCall& call : _renderer->calls) {
            if (call.color.g == 100) {
                art = &call;
            }
        }
        ASSERT_NE(art, nullptr);
        EXPECT_LT(art, Drawn(kDotRed)) << "drawn after what the button holds";
        EXPECT_FALSE(_canvas->GetLayout().HitTest(204.0f, 96.0f)) << "the badge is no part of the button's rect";
    }

    TEST_F(UIBadgeTest, SizeAndOffsetMoveTheBadgeAndNumbersFromAFileAreBounded) {
        auto& badge = ComponentOf<UIBadgeComponent>("Heroes");
        badge.size = 30.0f;
        badge.offsetX = -10.0f;
        badge.offsetY = 5.0f;
        Set("badge.heroes"_intern, 1);
        ExpectAround(Drawn(kDotRed), 190.0f, 105.0f, 30.0f, 30.0f);

        badge.size = -5.0f;
        Draw();
        ExpectAround(Drawn(kDotRed), 190.0f, 105.0f, UIBadgeComponent::kDotSize, UIBadgeComponent::kDotSize);

        badge.size = 1.0e30f;
        badge.offsetX = std::numeric_limits<float>::infinity();
        badge.offsetY = std::numeric_limits<float>::quiet_NaN();
        Draw();
        const DrawCall* dot = Drawn(kDotRed);
        ASSERT_NE(dot, nullptr);
        EXPECT_LE(dot->rect.w, UIBadgeComponent::kMaxSize + 2.0f * kEdge);
        EXPECT_TRUE(std::isfinite(dot->rect.x) && std::isfinite(dot->rect.y));
    }

    TEST_F(UIBadgeTest, ACountPillReadsTheCountUpTo99AndWidensWithItsText) {
        Set("badge.shop"_intern, 3);
        EXPECT_EQ(CountDrawn(kCountTextRed), 1u) << "one glyph";
        ExpectAround(Drawn(kPillRed), 400.0f, 100.0f, UIBadgeComponent::kCountSize, UIBadgeComponent::kCountSize);

        Set("badge.shop"_intern, 1000);
        EXPECT_EQ(CountDrawn(kCountTextRed), 3u) << "99+";
        const DrawCall* pill = Drawn(kPillRed);
        ASSERT_NE(pill, nullptr);
        EXPECT_GT(pill->rect.w, UIBadgeComponent::kCountSize + 2.0f * kEdge);
        EXPECT_NEAR(pill->rect.x + pill->rect.w * 0.5f, 400.0f, kEdge) << "it grows both ways";
        EXPECT_EQ(ComponentOf<UIBadgeComponent>("Menu").GetCount(), 1000u) << "only the text is capped";
    }

    TEST_F(UIBadgeTest, AThemeTokenColorsTheBadge) {
        UIThemes& themes = CoreManager::GetUIThemes();
        themes.Set("light"_intern, "alert", Color{150, 1, 1, 255});
        auto& badge = ComponentOf<UIBadgeComponent>("Heroes");
        badge.color = UIColor::FromToken("alert"_intern);
        El("Heroes").ResetTheme();
        Set("badge.heroes"_intern, 1);

        EXPECT_NE(Drawn(150), nullptr);
    }

}  // namespace BECore::Tests

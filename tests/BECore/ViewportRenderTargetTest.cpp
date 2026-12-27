#include <BECore/ViewportWidgetHarness.h>

namespace BECore::Tests {

    namespace {

        constexpr uint8_t kBackgroundRed = 201;

        constexpr const char* kCanvasScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent">
        <elements><element type="UIElement" name="Back" anchor="Stretch" ignoreSafeArea="true" color="201,20,30,255"/></elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class ViewportRenderTargetTest : public ViewportWidgetHarness {
        protected:
            [[nodiscard]] const char* ScenesXml() const override {
                return kCanvasScene;
            }
        };

    }  // namespace

    TEST_F(ViewportRenderTargetTest, TheCanvasIsLaidOutForThePanelsTarget) {
        _renderer->ClearCalls();

        Frame();

        const auto back = std::find_if(_renderer->calls.begin(), _renderer->calls.end(), [](const DrawCall& call) { return call.color.r == kBackgroundRed; });
        ASSERT_NE(back, _renderer->calls.end());
        ASSERT_NE(back->target, nullptr);
        const float targetWidth = static_cast<float>(back->target->GetWidth());
        const float targetHeight = static_cast<float>(back->target->GetHeight());
        EXPECT_NE(targetWidth, _renderer->width) << "a panel of the back buffer's size would tell nothing";
        EXPECT_NE(targetHeight, _renderer->height);
        EXPECT_FLOAT_EQ(back->rect.w, targetWidth);
        EXPECT_FLOAT_EQ(back->rect.h, targetHeight);
    }

}  // namespace BECore::Tests

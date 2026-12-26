#include <BECore/Renderer/ViewTransform.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    static_assert(ViewTransform{}.scale == 1.0f && ViewTransform{}.offsetX == 0.0f && ViewTransform{}.offsetY == 0.0f);
    static_assert(ViewTransform::Fit(400.0f, 200.0f, 800.0f, 400.0f).scale == 2.0f);

    // A camera at the centre of the view, not magnified, is no camera: the composed transform is the fit, bit for bit
    static_assert(ViewTransform::Fit(400.0f, 200.0f, 800.0f, 600.0f).Compose(ViewTransform::Camera(200.0f, 100.0f, 1.0f, 400.0f, 200.0f)) == ViewTransform::Fit(400.0f, 200.0f, 800.0f, 600.0f));

    TEST(ViewTransformTest, CompileTimeChecks) {}

    TEST(ViewTransformTest, ACameraShowsItsPositionAtTheViewCentreMagnifiedAboutIt) {
        const ViewTransform camera = ViewTransform::Camera(300.0f, 150.0f, 2.0f, 400.0f, 200.0f);

        const Rect centre = camera.ToOutput(300.0f, 150.0f, 10.0f, 10.0f);
        EXPECT_FLOAT_EQ(centre.x, 200.0f);
        EXPECT_FLOAT_EQ(centre.y, 100.0f);
        EXPECT_FLOAT_EQ(centre.w, 20.0f);
        EXPECT_FLOAT_EQ(camera.zoom, 2.0f);
    }

    TEST(ViewTransformTest, ComposeAppliesTheInnerMapFirstAndToViewInvertsBoth) {
        const ViewTransform fit = ViewTransform::Fit(400.0f, 200.0f, 800.0f, 600.0f);
        const ViewTransform camera = ViewTransform::Camera(300.0f, 150.0f, 3.0f, 400.0f, 200.0f);
        const ViewTransform both = fit.Compose(camera);

        const Rect inView = camera.ToOutput(310.0f, 140.0f, 5.0f, 7.0f);
        const Rect inOutput = fit.ToOutput(inView.x, inView.y, inView.w, inView.h);
        const Rect composed = both.ToOutput(310.0f, 140.0f, 5.0f, 7.0f);
        EXPECT_NEAR(composed.x, inOutput.x, 1e-3f);
        EXPECT_NEAR(composed.y, inOutput.y, 1e-3f);
        EXPECT_NEAR(composed.w, inOutput.w, 1e-3f);
        EXPECT_NEAR(composed.h, inOutput.h, 1e-3f);
        EXPECT_FLOAT_EQ(both.zoom, 3.0f) << "the fit is no part of the zoom";

        EXPECT_NEAR(both.ToViewX(composed.x), 310.0f, 1e-3f);
        EXPECT_NEAR(both.ToViewY(composed.y), 140.0f, 1e-3f);
    }

    TEST(ViewTransformTest, TheRasterScaleStepsUpWithTheZoomAndHoldsInsideAStep) {
        const ViewTransform fit{1080.0f / 700.0f};  // no float holds it exactly, so scale / zoom is not the fit to the last bit
        const auto zoomed = [&fit](float zoom) { return fit.Compose(ViewTransform::Camera(0.0f, 0.0f, zoom, 0.0f, 0.0f)); };

        EXPECT_EQ(fit.RasterScale(), fit.scale) << "no camera";
        EXPECT_EQ(zoomed(1.0f).RasterScale(), fit.scale);

        const float step = zoomed(1.1f).RasterScale();
        EXPECT_NEAR(step, fit.scale * std::exp2(0.25f), 1e-3f);
        for (int i = 0; i <= 100; ++i) {
            EXPECT_EQ(zoomed(1.001f + 0.00188f * static_cast<float>(i)).RasterScale(), step);  // up to 1.189, the end of the first step
        }
        EXPECT_NEAR(zoomed(2.0f).RasterScale(), fit.scale * 2.0f, 1e-3f) << "a zoom on a step stays on it";
        for (const float zoom : {0.3f, 0.5f, 0.9f, 1.3f, 40.0f}) {
            EXPECT_GE(zoomed(zoom).RasterScale(), zoomed(zoom).scale * 0.999f) << "a glyph is never stretched up, zoom " << zoom;
            EXPECT_LE(zoomed(zoom).RasterScale(), zoomed(zoom).scale * std::exp2(0.25f) * 1.001f) << zoom;
        }
    }

    TEST(ViewTransformTest, DefaultIsTheIdentity) {
        const ViewTransform identity;
        const Rect rect = identity.ToOutput(10.0f, 20.0f, 30.0f, 40.0f);

        EXPECT_FLOAT_EQ(rect.x, 10.0f);
        EXPECT_FLOAT_EQ(rect.y, 20.0f);
        EXPECT_FLOAT_EQ(rect.w, 30.0f);
        EXPECT_FLOAT_EQ(rect.h, 40.0f);
        EXPECT_FLOAT_EQ(identity.ToViewX(7.0f), 7.0f);
        EXPECT_FLOAT_EQ(identity.ToViewY(9.0f), 9.0f);
    }

    TEST(ViewTransformTest, FitScalesByTheTighterSideAndCentersTheOther) {
        // 400x200 into 800x600: the width allows 2x, the height 3x, so 2x and bars above and below.
        const ViewTransform wide = ViewTransform::Fit(400.0f, 200.0f, 800.0f, 600.0f);
        EXPECT_FLOAT_EQ(wide.scale, 2.0f);
        EXPECT_FLOAT_EQ(wide.offsetX, 0.0f);
        EXPECT_FLOAT_EQ(wide.offsetY, 100.0f);

        // 400x200 into 1600x400: the height allows 2x, the width 4x, so 2x and bars left and right.
        const ViewTransform tall = ViewTransform::Fit(400.0f, 200.0f, 1600.0f, 400.0f);
        EXPECT_FLOAT_EQ(tall.scale, 2.0f);
        EXPECT_FLOAT_EQ(tall.offsetX, 400.0f);
        EXPECT_FLOAT_EQ(tall.offsetY, 0.0f);
    }

    TEST(ViewTransformTest, FitShrinksAViewThatIsLargerThanTheOutput) {
        const ViewTransform shrink = ViewTransform::Fit(800.0f, 400.0f, 400.0f, 400.0f);

        EXPECT_FLOAT_EQ(shrink.scale, 0.5f);
        EXPECT_FLOAT_EQ(shrink.offsetX, 0.0f);
        EXPECT_FLOAT_EQ(shrink.offsetY, 100.0f);
    }

    TEST(ViewTransformTest, FitIsTheIdentityWhenASizeIsNotPositive) {
        for (const ViewTransform& t : {ViewTransform::Fit(0.0f, 200.0f, 800.0f, 600.0f), ViewTransform::Fit(400.0f, 0.0f, 800.0f, 600.0f), ViewTransform::Fit(400.0f, 200.0f, 0.0f, 600.0f),
                                       ViewTransform::Fit(400.0f, 200.0f, 800.0f, 0.0f), ViewTransform::Fit(-1.0f, 200.0f, 800.0f, 600.0f)}) {
            EXPECT_FLOAT_EQ(t.scale, 1.0f);
            EXPECT_FLOAT_EQ(t.offsetX, 0.0f);
            EXPECT_FLOAT_EQ(t.offsetY, 0.0f);
        }
    }

    TEST(ViewTransformTest, ToOutputScalesTheRectAndOffsetsItsOrigin) {
        const ViewTransform t = ViewTransform::Fit(400.0f, 200.0f, 800.0f, 600.0f);
        const Rect rect = t.ToOutput(10.0f, 20.0f, 30.0f, 40.0f);

        EXPECT_FLOAT_EQ(rect.x, 20.0f);
        EXPECT_FLOAT_EQ(rect.y, 140.0f);
        EXPECT_FLOAT_EQ(rect.w, 60.0f);
        EXPECT_FLOAT_EQ(rect.h, 80.0f);
    }

    TEST(ViewTransformTest, ToViewIsTheInverseOfToOutput) {
        const ViewTransform t = ViewTransform::Fit(840.0f, 760.0f, 1632.0f, 910.0f);
        const Rect rect = t.ToOutput(100.0f, 60.0f, 0.0f, 0.0f);

        EXPECT_NEAR(t.ToViewX(rect.x), 100.0f, 1e-3f);
        EXPECT_NEAR(t.ToViewY(rect.y), 60.0f, 1e-3f);
    }

    TEST(ViewTransformTest, TheViewCornersLandOnTheFittedArea) {
        const ViewTransform t = ViewTransform::Fit(840.0f, 760.0f, 1632.0f, 910.0f);
        const Rect whole = t.ToOutput(0.0f, 0.0f, 840.0f, 760.0f);

        // The height is the tight side: the view fills it and is centered across.
        EXPECT_NEAR(whole.y, 0.0f, 1e-3f);
        EXPECT_NEAR(whole.h, 910.0f, 1e-3f);
        EXPECT_NEAR(whole.x + whole.w * 0.5f, 1632.0f * 0.5f, 1e-3f);
    }

}  // namespace BECore::Tests

#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIScrollView.h>
#include <Common/Printers.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// An element that reports a fixed content fit
        class ContentElement : public UIElement {
        public:
            UIContentFit CheckContent(float /*width*/, float /*height*/, float /*scale*/) const override {
                return fit;
            }

            UIContentFit fit;
        };

        /// A popup element that is open and places its children where the layout left them (their rects stay empty), enough for the validator to walk into them
        class OpenPopupElement : public UIElement {
        public:
            [[nodiscard]] bool HasPopupChildren() const override {
                return true;
            }
            [[nodiscard]] bool IsPopupOpen() const override {
                return true;
            }
        };

        UILayoutContext Output(float width, float height) {
            UILayoutContext context;
            context.outputWidth = width;
            context.outputHeight = height;
            return context;
        }

        /// A canvas of 1000 x 500 units at scale 1, so the rects of the elements are the rects the test wrote down
        UICanvasLayout MakeCanvas() {
            UICanvasLayout canvas;
            canvas.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
            return canvas;
        }

        IntrusivePtr<UIElement> AddBox(UIElement& parent, const char* name, float x, float y, float width, float height) {
            auto box = parent.AddChild(PoolString::Intern(name));
            box->style.rect.x = UILength::Px(x);
            box->style.rect.y = UILength::Px(y);
            box->style.rect.width = UILength::Px(width);
            box->style.rect.height = UILength::Px(height);
            return box;
        }

        size_t CountOf(const Vector<UILayoutIssue>& issues, UILayoutIssueKind kind) {
            return static_cast<size_t>(std::count_if(issues.begin(), issues.end(), [kind](const UILayoutIssue& issue) { return issue.kind == kind; }));
        }

        /// The tall output of the bar tests: 400 x 600 around a 400 x 300 view, so bars of 150 above and below (scene y -150..0 and 300..450)
        UILayoutContext TallOutputWithBars() {
            UILayoutContext context = Output(400.0f, 600.0f);
            context.sceneViewWidth = 400.0f;
            context.sceneViewHeight = 300.0f;
            return context;
        }

        UICanvasLayout MakeExtendedCanvas() {
            UICanvasLayout canvas;
            canvas.params.space = CanvasSpace::SceneView;
            canvas.params.extendToOutput = true;
            return canvas;
        }

        /// A 200 x 60 row at the bottom of the canvas, @p lift units above its edge (the bar below the view is 150 high)
        IntrusivePtr<UIElement> AddBottomRow(UIElement& parent, const char* name, float lift) {
            auto row = AddBox(parent, name, 0.0f, -lift, 200.0f, 60.0f);
            row->style.rect.anchor = UIAnchor::Bottom;
            return row;
        }

        UILayoutValidatorOptions KeepOff(const char* name) {
            UILayoutValidatorOptions options;
            options.keepOffView.push_back(PoolString::Intern(name));
            return options;
        }

        constexpr size_t UILayoutIssueKindCount = EnumUtils<UILayoutIssueKind>::Count();

    }  // namespace

    TEST(UILayoutValidatorTest, ACleanLayoutHasNoIssues) {
        UICanvasLayout canvas = MakeCanvas();
        AddBox(*canvas.root, "A", 10.0f, 10.0f, 100.0f, 50.0f);
        auto button = AddBox(*canvas.root, "B", 200.0f, 10.0f, 100.0f, 50.0f);
        button->interactive = true;
        canvas.Update(Output(1000.0f, 500.0f));

        EXPECT_TRUE(canvas.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, TheTouchSizeIsTheShorterSideInWindowUnitsAndFiniteWithNoDensity) {
        const Rect rect{0.0f, 0.0f, 100.0f, 40.0f};

        EXPECT_FLOAT_EQ(UILayoutValidator::TouchTargetSize(rect, 3.0f, 2.0f), 60.0f);
        EXPECT_TRUE(std::isfinite(UILayoutValidator::TouchTargetSize(rect, 3.0f, 0.0f)));
    }

    TEST(UILayoutValidatorTest, AnElementOutsideTheCanvasIsReportedWithItsNameAndRect) {
        UICanvasLayout canvas = MakeCanvas();
        AddBox(*canvas.root, "Inside", 0.0f, 0.0f, 1000.0f, 500.0f);  // exactly the canvas
        AddBox(*canvas.root, "TooWide", 950.0f, 10.0f, 100.0f, 50.0f);
        AddBox(*canvas.root, "AboveTheTop", 10.0f, -5.0f, 50.0f, 50.0f);
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 2u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideCanvas);
        EXPECT_EQ(issues[0].element, "TooWide"_intern);
        EXPECT_FLOAT_EQ(issues[0].rect.w, 100.0f);
        EXPECT_EQ(issues[1].element, "AboveTheTop"_intern);
    }

    TEST(UILayoutValidatorTest, ARoundingErrorIsNotAnIssue) {
        UICanvasLayout canvas = MakeCanvas();
        AddBox(*canvas.root, "Edge", 900.0f, 0.0f, 100.004f, 50.0f);
        canvas.Update(Output(1000.0f, 500.0f));

        EXPECT_TRUE(canvas.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, ChildrenAreCheckedAgainstTheCanvasNotOnlyTheirParent) {
        UICanvasLayout canvas = MakeCanvas();
        auto panel = AddBox(*canvas.root, "Panel", 800.0f, 0.0f, 150.0f, 100.0f);
        AddBox(*panel, "Deep", 100.0f, 10.0f, 100.0f, 20.0f);    // x 900..1000 is inside; this one:
        AddBox(*panel, "Deeper", 120.0f, 40.0f, 100.0f, 20.0f);  // 920..1020 sticks out of the canvas
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].element, "Deeper"_intern);
    }

    TEST(UILayoutValidatorTest, TheSafeAreaIsCheckedOnlyWhenTheCanvasUsesIt) {
        UILayoutContext context = Output(1000.0f, 500.0f);
        context.safeArea = {0.0f, 40.0f, 1000.0f, 460.0f};  // a notch of 40 at the top

        UICanvasLayout free = MakeCanvas();
        AddBox(*free.root, "Header", 0.0f, 0.0f, 1000.0f, 30.0f);
        free.Update(context);
        EXPECT_TRUE(free.Validate({}).empty());

        UICanvasLayout safe = MakeCanvas();
        safe.params.useSafeArea = true;
        AddBox(*safe.root, "Header", 0.0f, -20.0f, 1000.0f, 30.0f);  // 20 units above the content: in the notch
        safe.Update(context);
        const auto issues = safe.Validate({});
        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideSafeArea);
    }

    TEST(UILayoutValidatorTest, ABackgroundThatIgnoresTheSafeAreaMayFillTheWholeCanvas) {
        UILayoutContext context = Output(1000.0f, 500.0f);
        context.safeArea = {50.0f, 40.0f, 900.0f, 420.0f};
        UICanvasLayout canvas = MakeCanvas();
        canvas.params.useSafeArea = true;
        auto background = canvas.root->AddChild("Background"_intern);
        background->style.rect.anchor = UIAnchor::Stretch;
        background->ignoreSafeArea = true;
        auto content = canvas.root->AddChild("Content"_intern);
        content->style.rect.anchor = UIAnchor::Stretch;
        canvas.Update(context);

        ExpectRect(background->rect, 0.0f, 0.0f, 1000.0f, 500.0f);  // the whole canvas, notch and sides included
        ExpectRect(content->rect, context.safeArea);
        EXPECT_TRUE(canvas.Validate({}).empty());

        background->ignoreSafeArea = false;  // without the flag a Stretch element is laid out in the content bounds
        canvas.Invalidate();
        canvas.Update(context);
        ExpectRect(background->rect, context.safeArea);
        EXPECT_TRUE(canvas.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, IgnoreSafeAreaCoversTheDescendantsOfTheElement) {
        UILayoutContext context = Output(1000.0f, 500.0f);
        context.safeArea = {50.0f, 40.0f, 900.0f, 420.0f};  // a notch of 40 at the top, 50 at the sides
        UICanvasLayout canvas = MakeCanvas();
        canvas.params.useSafeArea = true;
        auto bar = AddBox(*canvas.root, "Bar", 0.0f, 0.0f, 1000.0f, 100.0f);  // from the corner of the whole canvas
        bar->ignoreSafeArea = true;
        auto child = AddBox(*bar, "Child", 10.0f, 5.0f, 300.0f, 30.0f);  // y 5..35: in the notch
        AddBox(*child, "Grandchild", 5.0f, 5.0f, 100.0f, 20.0f);
        auto row = AddBox(*bar, "Row", 400.0f, 5.0f, 300.0f, 30.0f);
        row->layout = UILayoutKind::Stack;
        row->style.stack.direction = UIStackDirection::Horizontal;
        AddBox(*row, "Cell1", 0.0f, 0.0f, 100.0f, 30.0f);
        AddBox(*row, "Cell2", 0.0f, 0.0f, 100.0f, 30.0f);
        canvas.Update(context);

        EXPECT_TRUE(canvas.Validate({}).empty());

        // The same tree without the flag, put on the same absolute place (offsets count from the safe area then): the safe area applies to the root child and everything under it
        bar->ignoreSafeArea = false;
        bar->style.rect.x = UILength::Px(-50.0f);
        bar->style.rect.y = UILength::Px(-40.0f);
        canvas.Invalidate();
        canvas.Update(context);
        const auto issues = canvas.Validate({});
        EXPECT_EQ(CountOf(issues, UILayoutIssueKind::OutsideSafeArea), 6u);
    }

    TEST(UILayoutValidatorTest, ADescendantOfAnIgnoringElementIsStillCheckedAgainstTheCanvas) {
        UILayoutContext context = Output(1000.0f, 500.0f);
        context.safeArea = {50.0f, 40.0f, 900.0f, 420.0f};
        UICanvasLayout canvas = MakeCanvas();
        canvas.params.useSafeArea = true;
        auto bar = AddBox(*canvas.root, "Bar", 0.0f, 0.0f, 1000.0f, 100.0f);
        bar->ignoreSafeArea = true;
        auto child = AddBox(*bar, "Child", 10.0f, 5.0f, 300.0f, 30.0f);
        AddBox(*child, "Grandchild", 5.0f, -20.0f, 100.0f, 20.0f);  // y -15..5: above the canvas
        canvas.Update(context);

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideCanvas);
        EXPECT_EQ(issues[0].element, "Grandchild"_intern);
    }

    TEST(UILayoutValidatorTest, TheFlagOfADeeperElementMeansNothingAndItsSiblingsKeepTheSafeArea) {
        UILayoutContext context = Output(1000.0f, 500.0f);
        context.safeArea = {50.0f, 40.0f, 900.0f, 420.0f};
        UICanvasLayout canvas = MakeCanvas();
        canvas.params.useSafeArea = true;
        auto panel = AddBox(*canvas.root, "Panel", 0.0f, 0.0f, 500.0f, 200.0f);  // from the corner of the safe area
        auto flagged = AddBox(*panel, "Flagged", 0.0f, -20.0f, 100.0f, 20.0f);   // y 20..40: leaves the safe area (40..)
        flagged->ignoreSafeArea = true;
        AddBox(*panel, "Plain", 200.0f, -20.0f, 100.0f, 20.0f);
        canvas.Update(context);

        const auto issues = canvas.Validate({});

        EXPECT_EQ(CountOf(issues, UILayoutIssueKind::OutsideSafeArea), 2u);
        EXPECT_EQ(CountOf(issues, UILayoutIssueKind::OutsideCanvas), 0u);
    }

    TEST(UILayoutValidatorTest, AnElementInTheBarOfAnExtendedCanvasIsInsideItButOnePastTheOutputIsNot) {
        UILayoutContext context = Output(400.0f, 600.0f);  // a 400 x 300 view: bars of 150 above and below
        context.sceneViewWidth = 400.0f;
        context.sceneViewHeight = 300.0f;
        UICanvasLayout canvas;
        canvas.params.space = CanvasSpace::SceneView;
        canvas.params.extendToOutput = true;
        AddBox(*canvas.root, "InTheBar", 10.0f, 10.0f, 100.0f, 40.0f);       // offsets are from the corner of the bounds: scene y -140, above the view
        AddBox(*canvas.root, "BelowTheView", 10.0f, 550.0f, 100.0f, 40.0f);  // scene y 400..440
        canvas.Update(context);
        EXPECT_TRUE(canvas.Validate({}).empty());

        AddBox(*canvas.root, "PastTheOutput", 10.0f, 580.0f, 100.0f, 40.0f);  // ends at scene y 470, the canvas at 450
        canvas.Invalidate();
        canvas.Update(context);
        const auto issues = canvas.Validate({});
        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideCanvas);
        EXPECT_EQ(issues[0].element, "PastTheOutput"_intern);

        // The same element is outside a canvas that is not extended: its bounds are the view
        UICanvasLayout plain;
        plain.params.space = CanvasSpace::SceneView;
        AddBox(*plain.root, "BelowTheView", 10.0f, 400.0f, 100.0f, 40.0f);
        plain.Update(context);
        EXPECT_EQ(CountOf(plain.Validate({}), UILayoutIssueKind::OutsideCanvas), 1u);
    }

    TEST(UILayoutValidatorTest, TheSafeAreaOfAnExtendedCanvasStillReports) {
        UILayoutContext context = Output(400.0f, 600.0f);
        context.sceneViewWidth = 400.0f;
        context.sceneViewHeight = 300.0f;
        context.safeArea = {0.0f, 50.0f, 400.0f, 550.0f};  // a notch of 50 at the top of the output: scene y from -100
        UICanvasLayout canvas;
        canvas.params.space = CanvasSpace::SceneView;
        canvas.params.extendToOutput = true;
        canvas.params.useSafeArea = true;
        auto inNotch = AddBox(*canvas.root, "InNotch", 10.0f, -20.0f, 100.0f, 40.0f);  // 20 above the content, which starts at -100: scene y -120
        inNotch->style.rect.anchor = UIAnchor::TopLeft;
        auto fine = AddBox(*canvas.root, "Fine", 10.0f, 10.0f, 100.0f, 40.0f);
        fine->style.rect.anchor = UIAnchor::TopLeft;
        canvas.Update(context);

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideSafeArea);
        EXPECT_EQ(issues[0].element, "InNotch"_intern);
    }

    TEST(UILayoutValidatorTest, ARowOnTheBarOfAnExtendedCanvasPassesAndOneReachingIntoTheViewIsReported) {
        UICanvasLayout canvas = MakeExtendedCanvas();
        AddBottomRow(*canvas.root, "Bar", 10.0f);  // scene y 380..440
        canvas.Update(TallOutputWithBars());
        EXPECT_TRUE(canvas.Validate(KeepOff("Bar")).empty());

        UICanvasLayout reaching = MakeExtendedCanvas();
        AddBottomRow(*reaching.root, "Bar", 100.0f);  // scene y 290..350: 10 units over the view, which ends at 300
        reaching.Update(TallOutputWithBars());
        const auto issues = reaching.Validate(KeepOff("Bar"));

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OverlapsSceneView);
        EXPECT_EQ(issues[0].element, "Bar"_intern);
        EXPECT_FLOAT_EQ(issues[0].rect.x, 100.0f);
        EXPECT_FLOAT_EQ(issues[0].rect.y, 290.0f);
        EXPECT_FLOAT_EQ(issues[0].rect.w, 200.0f);
        EXPECT_FLOAT_EQ(issues[0].rect.h, 60.0f);
    }

    TEST(UILayoutValidatorTest, ARowThatOnlyTouchesTheViewIsNotOverlappingIt) {
        UICanvasLayout canvas = MakeExtendedCanvas();
        AddBottomRow(*canvas.root, "Bar", 90.0f);  // scene y 300..360
        canvas.Update(TallOutputWithBars());

        EXPECT_TRUE(canvas.Validate(KeepOff("Bar")).empty());
    }

    TEST(UILayoutValidatorTest, ADescendantOfANamedRootChildIsFoundAndAnUnnamedSiblingIsNotChecked) {
        UICanvasLayout canvas = MakeExtendedCanvas();
        AddBox(*canvas.root, "Board", 0.0f, 150.0f, 400.0f, 300.0f);  // the view itself: not named, not checked
        auto bar = AddBottomRow(*canvas.root, "Bar", 0.0f);           // a plate filling the bar below the view: scene y 300..450
        bar->style.rect.height = UILength::Px(150.0f);
        bar->style.rect.width = UILength::Px(400.0f);
        auto reach = AddBox(*bar, "Reach", 10.0f, -30.0f, 50.0f, 20.0f);  // 30 above the plate: scene y 270..290, in the view
        AddBox(*reach, "Deeper", 0.0f, 0.0f, 10.0f, 10.0f);               // also in the view, but the first one on its path is the one reported
        canvas.Update(TallOutputWithBars());

        const auto issues = canvas.Validate(KeepOff("Bar"));

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OverlapsSceneView);
        EXPECT_EQ(issues[0].element, "Reach"_intern);
    }

    TEST(UILayoutValidatorTest, ARowHiddenByItsStyleIsNotReportedAsOverlappingTheView) {
        UICanvasLayout canvas = MakeExtendedCanvas();
        auto row = AddBottomRow(*canvas.root, "Bar", 100.0f);
        row->style.visible = false;
        canvas.Update(TallOutputWithBars());

        EXPECT_TRUE(canvas.Validate(KeepOff("Bar")).empty());
    }

    TEST(UILayoutValidatorTest, ARowOnACanvasWithNoBarOverlapsTheViewUnlessAVariantHidesIt) {
        const UILayoutContext landscape = [] {
            UILayoutContext context = Output(600.0f, 300.0f);  // the output is the view: no bar, `viewBounds` is `bounds`
            context.sceneViewWidth = 600.0f;
            context.sceneViewHeight = 300.0f;
            return context;
        }();
        UICanvasLayout canvas = MakeExtendedCanvas();
        AddBottomRow(*canvas.root, "Bar", 10.0f);
        canvas.Update(landscape);
        const auto issues = canvas.Validate(KeepOff("Bar"));
        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OverlapsSceneView);

        UIVariant noBar;
        noBar.when.orientation = UIOrientation::Landscape;
        UIElementOverride hide;
        hide.element = "Bar"_intern;
        hide.visible = false;
        noBar.overrides.push_back(hide);
        canvas.variants.push_back(noBar);
        canvas.Invalidate();
        canvas.Update(landscape);
        EXPECT_TRUE(canvas.Validate(KeepOff("Bar")).empty());
    }

    TEST(UILayoutValidatorTest, WithoutNamesInKeepOffViewNothingIsReportedForTheView) {
        UICanvasLayout canvas = MakeExtendedCanvas();
        AddBottomRow(*canvas.root, "Bar", 100.0f);
        canvas.Update(TallOutputWithBars());

        EXPECT_TRUE(canvas.Validate({}).empty());
        EXPECT_TRUE(canvas.Validate(KeepOff("Other")).empty()) << "a name that is not a child of the root keeps nothing off the view";
    }

    TEST(UILayoutValidatorTest, SiblingsOfAStackThatOverlapAreReported) {
        UICanvasLayout canvas = MakeCanvas();
        canvas.root->layout = UILayoutKind::Stack;
        canvas.root->style.stack.spacing = -10.0f;  // pulls the rows into each other
        AddBox(*canvas.root, "Row1", 0.0f, 0.0f, 100.0f, 40.0f);
        AddBox(*canvas.root, "Row2", 0.0f, 0.0f, 100.0f, 40.0f);
        AddBox(*canvas.root, "Row3", 0.0f, 0.0f, 100.0f, 40.0f);
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(CountOf(issues, UILayoutIssueKind::SiblingsOverlap), 2u);  // Row1/Row2 and Row2/Row3; Row1 and Row3 only touch
        EXPECT_EQ(issues[0].element, "Row1"_intern);
        EXPECT_EQ(issues[0].other, "Row2"_intern);
    }

    TEST(UILayoutValidatorTest, ARegularStackAndOverlappingAnchoredElementsAreFine) {
        UICanvasLayout stack = MakeCanvas();
        stack.root->layout = UILayoutKind::Stack;
        stack.root->style.stack.spacing = 8.0f;
        AddBox(*stack.root, "Row1", 0.0f, 0.0f, 100.0f, 40.0f);
        AddBox(*stack.root, "Row2", 0.0f, 0.0f, 100.0f, 40.0f);
        stack.Update(Output(1000.0f, 500.0f));
        EXPECT_TRUE(stack.Validate({}).empty());

        UICanvasLayout anchored = MakeCanvas();  // a label on top of a panel is how anchored layouts are used
        AddBox(*anchored.root, "Panel", 10.0f, 10.0f, 200.0f, 100.0f);
        AddBox(*anchored.root, "Label", 20.0f, 20.0f, 100.0f, 20.0f);
        anchored.Update(Output(1000.0f, 500.0f));
        EXPECT_TRUE(anchored.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, AnInteractiveElementSmallerThanTheMinimumTouchSizeIsReported) {
        UICanvasLayout canvas = MakeCanvas();
        auto small = AddBox(*canvas.root, "Small", 10.0f, 10.0f, 100.0f, 20.0f);
        small->interactive = true;
        auto ok = AddBox(*canvas.root, "Ok", 10.0f, 100.0f, 100.0f, 32.0f);
        ok->interactive = true;
        AddBox(*canvas.root, "Decoration", 10.0f, 200.0f, 5.0f, 5.0f);  // not interactive: any size
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::TouchTargetTooSmall);
        EXPECT_EQ(issues[0].element, "Small"_intern);
    }

    TEST(UILayoutValidatorTest, TheTouchSizeIsWhatTheUserSeesNotTheUnits) {
        UICanvasLayout canvas = MakeCanvas();
        auto button = AddBox(*canvas.root, "Button", 10.0f, 10.0f, 60.0f, 20.0f);
        button->interactive = true;
        UILayoutValidatorOptions options;
        options.minTouchSize = 32.0f;

        canvas.params.scaleMode = CanvasScaleMode::ScaleWithScreen;
        canvas.Update(Output(2560.0f, 1440.0f));  // scale 2: 20 units are 40 px
        EXPECT_TRUE(canvas.Validate(options).empty());

        options.pixelDensity = 2.0f;  // ...but on a display with twice the pixels that is 20 window units again
        EXPECT_EQ(CountOf(canvas.Validate(options), UILayoutIssueKind::TouchTargetTooSmall), 1u);

        options.pixelDensity = 1.0f;
        canvas.Update(Output(640.0f, 360.0f));  // scale 0.5: 10 px
        EXPECT_EQ(CountOf(canvas.Validate(options), UILayoutIssueKind::TouchTargetTooSmall), 1u);
    }

    TEST(UILayoutValidatorTest, TheTouchRuleLetsFloatNoiseThroughAndSurvivesADensityOfZero) {
        const auto tooSmall = [](float side, float density) { return UILayoutValidator::IsTouchTargetTooSmall({0.0f, 0.0f, 100.0f, side}, 1.0f, density, 32.0f); };
        EXPECT_FALSE(tooSmall(32.0f, 1.0f));
        EXPECT_FALSE(tooSmall(31.995f, 1.0f));
        EXPECT_TRUE(tooSmall(31.9f, 1.0f));
        EXPECT_FALSE(tooSmall(1.0f, 0.0f));
        EXPECT_TRUE(tooSmall(0.0f, 0.0f));
    }

    TEST(UILayoutValidatorTest, AContentThatDoesNotFitAndCannotShrinkIsReported) {
        UICanvasLayout canvas = MakeCanvas();
        auto stuck = New<ContentElement>();
        stuck->name = "Stuck"_intern;
        stuck->fit = {true, false, false};
        auto shrinks = New<ContentElement>();
        shrinks->name = "Shrinks"_intern;
        shrinks->fit = {true, false, true};
        auto fits = New<ContentElement>();
        fits->name = "Fits"_intern;
        fits->fit = {true, true, false};
        for (auto& element : {stuck, shrinks, fits}) {
            element->style.rect.width = UILength::Px(10.0f);
            element->style.rect.height = UILength::Px(10.0f);
            canvas.root->children.push_back(element);
        }
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::TextDoesNotFit);
        EXPECT_EQ(issues[0].element, "Stuck"_intern);

        UILayoutValidatorOptions withCut;
        withCut.reportCutText = true;
        const auto cut = canvas.Validate(withCut);

        ASSERT_EQ(cut.size(), 2u);
        EXPECT_EQ(cut[1].element, "Shrinks"_intern);
    }

    TEST(UILayoutValidatorTest, HiddenElementsAreSkippedWithTheirSubtree) {
        UICanvasLayout canvas = MakeCanvas();
        auto hidden = AddBox(*canvas.root, "Hidden", 5000.0f, 0.0f, 100.0f, 100.0f);
        hidden->style.visible = false;
        auto inner = AddBox(*hidden, "Inner", 0.0f, 0.0f, 5.0f, 5.0f);
        inner->interactive = true;
        canvas.Update(Output(1000.0f, 500.0f));

        EXPECT_TRUE(canvas.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, AnEmptyElementCannotStickOut) {
        UICanvasLayout canvas = MakeCanvas();
        AddBox(*canvas.root, "Nothing", 5000.0f, 5000.0f, 0.0f, 0.0f);
        canvas.Update(Output(1000.0f, 500.0f));

        EXPECT_TRUE(canvas.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, AVisibleInteractiveElementWithNoSizeIsATouchTargetThatIsTooSmall) {
        UICanvasLayout canvas = MakeCanvas();
        auto button = AddBox(*canvas.root, "Button", 10.0f, 10.0f, 0.0f, 0.0f);
        button->interactive = true;
        canvas.Update(Output(1000.0f, 500.0f));

        EXPECT_EQ(CountOf(canvas.Validate({}), UILayoutIssueKind::TouchTargetTooSmall), 1u);
    }

    // ---- regions ----------------------------------------------------------------------------------------------------------

    namespace {

        constexpr const char* kRegionName = "table.plate";

        /// A 120 x 60 element in the region "table.plate" of 300 x 100 at (100, 100); a canvas of 1000 x 500 units
        UICanvasLayout MakeRegionCanvas(const char* regionName = kRegionName) {
            UICanvasLayout canvas = MakeCanvas();
            canvas.regions.Set(PoolString::Intern(kRegionName), {100.0f, 100.0f, 300.0f, 100.0f});
            AddBox(*canvas.root, "Plate", 0.0f, 0.0f, 120.0f, 60.0f)->style.rect.region = PoolString::Intern(regionName);
            return canvas;
        }

    }  // namespace

    TEST(UILayoutValidatorTest, ARegionThatIsNotPublishedIsMissingAndTheElementFallsBackToItsParent) {
        UICanvasLayout canvas = MakeRegionCanvas("table.gone");
        auto plate = canvas.root->children[0];
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::MissingRegion);
        EXPECT_EQ(issues[0].element, "Plate"_intern);
        EXPECT_EQ(issues[0].other, "table.gone"_intern);
        EXPECT_FLOAT_EQ(plate->rect.x, 0.0f);  // laid out in the canvas, as with no region

        UICanvasLayout published = MakeRegionCanvas();  // the broken copy's repair: the name that is published
        published.Update(Output(1000.0f, 500.0f));
        EXPECT_TRUE(published.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, AnElementThatSticksOutOfItsRegionIsReportedAndOneInsideIsNot) {
        UICanvasLayout canvas = MakeRegionCanvas();
        auto plate = canvas.root->children[0];
        plate->style.rect.width = UILength::Percent(100.0f);  // the whole region
        canvas.Update(Output(1000.0f, 500.0f));
        EXPECT_TRUE(canvas.Validate({}).empty());

        plate->style.rect.width = UILength::Percent(120.0f);  // 360 in a region of 300
        canvas.Invalidate();
        canvas.Update(Output(1000.0f, 500.0f));
        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideRegion);
        EXPECT_EQ(issues[0].element, "Plate"_intern);
        EXPECT_EQ(issues[0].other, "table.plate"_intern);
        EXPECT_FLOAT_EQ(issues[0].rect.w, 360.0f);
    }

    TEST(UILayoutValidatorTest, AnElementInsideItsRegionStillAnswersToTheCanvas) {
        UICanvasLayout canvas = MakeCanvas();
        canvas.regions.Set("table.edge"_intern, {800.0f, 100.0f, 300.0f, 100.0f});  // 100 units of it are past the canvas
        auto plate = AddBox(*canvas.root, "Plate", 0.0f, 0.0f, 120.0f, 60.0f);
        plate->style.rect.region = "table.edge"_intern;
        plate->style.rect.width = UILength::Percent(120.0f);
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        EXPECT_EQ(CountOf(issues, UILayoutIssueKind::OutsideCanvas), 1u);
        EXPECT_EQ(CountOf(issues, UILayoutIssueKind::OutsideRegion), 1u);

        plate->style.rect.width = UILength::Percent(100.0f);  // fills the region: inside it, still outside the canvas
        canvas.Invalidate();
        canvas.Update(Output(1000.0f, 500.0f));
        const auto filling = canvas.Validate({});
        EXPECT_EQ(CountOf(filling, UILayoutIssueKind::OutsideCanvas), 1u);
        EXPECT_EQ(CountOf(filling, UILayoutIssueKind::OutsideRegion), 0u);
    }

    TEST(UILayoutValidatorTest, ARegionOfAStackChildIsIgnoredAndTheStackItselfMayNameOne) {
        UICanvasLayout canvas = MakeCanvas();
        canvas.regions.Set("table.row"_intern, {100.0f, 100.0f, 300.0f, 100.0f});
        canvas.regions.Set("table.cell"_intern, {600.0f, 100.0f, 100.0f, 100.0f});
        auto row = AddBox(*canvas.root, "Row", 0.0f, 0.0f, 300.0f, 100.0f);
        row->layout = UILayoutKind::Stack;
        row->style.rect.region = "table.row"_intern;
        auto cell = AddBox(*row, "Cell", 0.0f, 0.0f, 100.0f, 50.0f);
        canvas.Update(Output(1000.0f, 500.0f));
        EXPECT_TRUE(canvas.Validate({}).empty());

        cell->style.rect.region = "table.cell"_intern;
        canvas.Invalidate();
        canvas.Update(Output(1000.0f, 500.0f));
        const auto issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::RegionIgnored);
        EXPECT_EQ(issues[0].element, "Cell"_intern);
        EXPECT_EQ(issues[0].other, "table.cell"_intern);
        EXPECT_FLOAT_EQ(cell->rect.x, 100.0f);  // placed by the stack, not by the region
    }

    TEST(UILayoutValidatorTest, ARegionOfAPopupChildIsIgnored) {
        UICanvasLayout canvas = MakeCanvas();
        canvas.regions.Set("table.item"_intern, {600.0f, 100.0f, 100.0f, 100.0f});
        auto popup = New<OpenPopupElement>();
        popup->name = "Popup"_intern;
        canvas.root->children.push_back(popup);
        auto item = AddBox(*popup, "Item", 0.0f, 0.0f, 50.0f, 20.0f);
        item->style.rect.region = "table.item"_intern;
        canvas.Update(Output(1000.0f, 500.0f));

        const auto issues = canvas.Validate({});

        ASSERT_EQ(CountOf(issues, UILayoutIssueKind::RegionIgnored), 1u);
        EXPECT_EQ(CountOf(issues, UILayoutIssueKind::MissingRegion), 0u);
    }

    TEST(UILayoutValidatorTest, AHiddenElementWithAMissingRegionIsNotChecked) {
        UICanvasLayout canvas = MakeRegionCanvas("table.gone");
        canvas.root->children[0]->style.visible = false;
        canvas.Update(Output(1000.0f, 500.0f));

        EXPECT_TRUE(canvas.Validate({}).empty());
    }

    TEST(UILayoutValidatorTest, EveryIssueNamesTheElementAtFaultInTheTree) {
        UILayoutContext context = Output(1000.0f, 500.0f);
        context.safeArea = {0.0f, 40.0f, 1000.0f, 420.0f};
        UICanvasLayout canvas = MakeCanvas();
        canvas.params.useSafeArea = true;
        canvas.regions.Set("board"_intern, {600.0f, 300.0f, 50.0f, 50.0f});
        AddBox(*canvas.root, "Notch", 0.0f, -20.0f, 100.0f, 30.0f);
        AddBox(*canvas.root, "Out", 950.0f, 100.0f, 100.0f, 50.0f);
        AddBox(*canvas.root, "Tiny", 100.0f, 100.0f, 10.0f, 10.0f)->interactive = true;
        auto stuck = New<ContentElement>();
        stuck->name = "Stuck"_intern;
        stuck->fit = {true, false, false};
        stuck->style.rect.x = UILength::Px(300.0f);
        stuck->style.rect.y = UILength::Px(100.0f);
        stuck->style.rect.width = UILength::Px(20.0f);
        stuck->style.rect.height = UILength::Px(20.0f);
        canvas.root->children.push_back(stuck);
        auto row = AddBox(*canvas.root, "Row", 200.0f, 200.0f, 200.0f, 200.0f);
        row->layout = UILayoutKind::Stack;
        row->style.stack.spacing = -10.0f;
        AddBox(*row, "First", 0.0f, 0.0f, 100.0f, 40.0f);
        AddBox(*row, "Second", 0.0f, 0.0f, 100.0f, 40.0f);
        AddBox(*row, "Cell", 0.0f, 0.0f, 20.0f, 20.0f)->style.rect.region = "board"_intern;
        AddBox(*canvas.root, "Plate", 500.0f, 100.0f, 50.0f, 50.0f)->style.rect.region = "gone"_intern;
        AddBox(*canvas.root, "Wide", 0.0f, 0.0f, 120.0f, 60.0f)->style.rect.region = "board"_intern;
        auto view = New<UIScrollView>();
        view->name = "View"_intern;
        view->style.rect.x = UILength::Px(700.0f);
        view->style.rect.y = UILength::Px(100.0f);
        view->style.rect.width = UILength::Px(100.0f);
        view->style.rect.height = UILength::Px(100.0f);
        canvas.root->children.push_back(view);
        AddBox(*view, "Sideways", 0.0f, 0.0f, 150.0f, 20.0f);
        UICanvasLayout extended = MakeExtendedCanvas();
        AddBottomRow(*extended.root, "Bar", 200.0f);
        canvas.Update(context);
        extended.Update(TallOutputWithBars());

        Vector<UILayoutIssue> issues = canvas.Validate({});
        const Vector<UILayoutIssue> viewIssues = extended.Validate(KeepOff("Bar"));
        issues.insert(issues.end(), viewIssues.begin(), viewIssues.end());

        bool seen[UILayoutIssueKindCount] = {};
        for (const UILayoutIssue& issue : issues) {
            seen[static_cast<size_t>(issue.kind)] = true;
            ASSERT_NE(issue.source, nullptr) << String(EnumUtils<UILayoutIssueKind>::ToString(issue.kind)).c_str();
            EXPECT_EQ(issue.source->name, issue.element);
            EXPECT_FLOAT_EQ(issue.source->rect.x, issue.rect.x);
            EXPECT_FLOAT_EQ(issue.source->rect.w, issue.rect.w);
            // A stable pointer into one of the two trees
            EXPECT_TRUE(canvas.root->FindByName(issue.element) == issue.source || extended.root->FindByName(issue.element) == issue.source);
        }
        for (size_t kind = 0; kind < UILayoutIssueKindCount; ++kind) {
            EXPECT_TRUE(seen[kind]) << "no issue of kind " << String(EnumUtils<UILayoutIssueKind>::ToString(static_cast<UILayoutIssueKind>(kind))).c_str();
        }
    }

    TEST(UILayoutValidatorTest, WhatAScrollViewCutsIsCheckedAcrossItsAxisOnly) {
        UICanvasLayout canvas = MakeCanvas();
        auto view = New<UIScrollView>();
        view->name = "View"_intern;
        view->style.rect.width = UILength::Px(200.0f);
        view->style.rect.height = UILength::Px(300.0f);
        canvas.root->children.push_back(view);
        AddBox(*view, "far", 0.0f, 900.0f, 200.0f, 50.0f);
        auto wide = AddBox(*view, "wide", 0.0f, 0.0f, 260.0f, 50.0f);
        AddBox(*wide, "deep", 0.0f, 600.0f, 50.0f, 50.0f)->style.rect.region = "board"_intern;
        auto inner = New<UIScrollView>();
        inner->name = "Inner"_intern;
        inner->scrollAxis = UIScrollAxis::Horizontal;
        inner->style.rect.y = UILength::Px(100.0f);
        inner->style.rect.width = UILength::Px(200.0f);
        inner->style.rect.height = UILength::Px(60.0f);
        view->children.push_back(inner);
        AddBox(*inner, "right", 900.0f, 0.0f, 50.0f, 60.0f);
        AddBox(*inner, "tall", 0.0f, 0.0f, 50.0f, 90.0f);
        canvas.regions.Set("board"_intern, Rect{0.0f, 0.0f, 10.0f, 10.0f});
        canvas.Update(Output(1000.0f, 500.0f));

        const Vector<UILayoutIssue> issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 3u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideScrollView);
        EXPECT_EQ(issues[0].element, "wide"_intern);
        EXPECT_EQ(issues[0].other, "View"_intern);
        EXPECT_EQ(issues[1].kind, UILayoutIssueKind::RegionIgnored);
        EXPECT_EQ(issues[1].element, "deep"_intern);
        EXPECT_EQ(issues[2].kind, UILayoutIssueKind::OutsideScrollView);
        EXPECT_EQ(issues[2].element, "tall"_intern);
        EXPECT_EQ(issues[2].other, "Inner"_intern) << "the nearest view cuts it";
    }

    TEST(UILayoutValidatorTest, TheScrollViewItselfHasToBeOnTheCanvas) {
        UICanvasLayout canvas = MakeCanvas();
        auto view = New<UIScrollView>();
        view->name = "View"_intern;
        view->style.rect.width = UILength::Px(200.0f);
        view->style.rect.height = UILength::Px(900.0f);
        canvas.root->children.push_back(view);
        canvas.Update(Output(1000.0f, 500.0f));

        const Vector<UILayoutIssue> issues = canvas.Validate({});

        ASSERT_EQ(issues.size(), 1u);
        EXPECT_EQ(issues[0].kind, UILayoutIssueKind::OutsideCanvas);
    }

}  // namespace BECore::Tests

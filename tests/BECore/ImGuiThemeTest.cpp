#include <Apps/AppEditorTools.h>
#include <BECore/Reflection/ClassMeta.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/ComponentCategories.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TouchGesture.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        /// Smallest luminance step that still reads as a different surface on a dark theme
        constexpr float kMinSurfaceStep = 0.025f;
        constexpr float kMinTextContrast = 0.35f;

        float Luminance(const ImVec4& colour) {
            return 0.2126f * colour.x + 0.7152f * colour.y + 0.0722f * colour.z;
        }

        bool SameColour(const ImVec4& a, const ImVec4& b) {
            return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
        }

        bool SameSizes(const ImGuiStyle& a, const ImGuiStyle& b) {
            return a.WindowPadding.x == b.WindowPadding.x && a.WindowPadding.y == b.WindowPadding.y && a.FramePadding.x == b.FramePadding.x && a.ItemSpacing.y == b.ItemSpacing.y &&
                   a.FrameRounding == b.FrameRounding && a.PopupRounding == b.PopupRounding && a.ScrollbarSize == b.ScrollbarSize && a.GrabMinSize == b.GrabMinSize &&
                   a.IndentSpacing == b.IndentSpacing;
        }

        bool SameVec(const ImVec2& a, const ImVec2& b) {
            return a.x == b.x && a.y == b.y;
        }

        /// Every size the profiles differ in, not the few SameSizes compares
        bool SameProfileSizes(const ImGuiStyle& a, const ImGuiStyle& b) {
            return SameVec(a.WindowPadding, b.WindowPadding) && SameVec(a.FramePadding, b.FramePadding) && SameVec(a.ItemSpacing, b.ItemSpacing) && SameVec(a.ItemInnerSpacing, b.ItemInnerSpacing) &&
                   SameVec(a.CellPadding, b.CellPadding) && SameVec(a.TouchExtraPadding, b.TouchExtraPadding) && a.IndentSpacing == b.IndentSpacing && a.ScrollbarSize == b.ScrollbarSize &&
                   a.GrabMinSize == b.GrabMinSize && a.FrameRounding == b.FrameRounding;
        }

        /// Text height of a frame at scale 1: the UI font at the factor of the profile and the padding above and below
        float FrameHeight(const ImGuiStyle& style, ImGuiSizeProfile profile) {
            return kUiFontSize * GetImGuiFontFactor(profile) + 2.0f * style.FramePadding.y;
        }

    }  // namespace

    TEST(ImGuiThemeTest, APanelStandsOutOfTheGapAFieldIsSunkIntoItAndAButtonIsRaisedOnIt) {
        const ImGuiPalette& p = GetImGuiPalette();
        EXPECT_GE(Luminance(p.panelBg) - Luminance(p.windowBg), kMinSurfaceStep);
        EXPECT_GE(Luminance(p.panelBg) - Luminance(p.frameBg), kMinSurfaceStep);
        EXPECT_GE(Luminance(p.raised) - Luminance(p.panelBg), kMinSurfaceStep);
    }

    TEST(ImGuiThemeTest, NoCategoryTakesTheColourOfThePersonOrOfAnAgent) {
        const ImGuiPalette& p = GetImGuiPalette();
        for (const StringView name : kBuiltInComponentCategories) {
            ClassMeta meta;
            meta.category = name;
            const Optional<Color> color = CategoryColor(meta);
            ASSERT_TRUE(color.has_value()) << name.data();
            const ImU32 drawn = IM_COL32(color->r, color->g, color->b, color->a);
            EXPECT_NE(drawn, ImGui::ColorConvertFloat4ToU32(p.accent)) << name.data();
            EXPECT_NE(drawn, ImGui::ColorConvertFloat4ToU32(p.agent)) << name.data();
        }
    }

    TEST(ImGuiThemeTest, TheAccentAndTheTextAreNotTheSameColour) {
        const ImGuiPalette& p = GetImGuiPalette();
        EXPECT_FALSE(SameColour(p.accent, p.text));
        EXPECT_GE(std::fabs(Luminance(p.text) - Luminance(p.accent)), kMinTextContrast * 0.5f);
        EXPECT_GE(Luminance(p.text) - Luminance(p.panelBg), kMinTextContrast);
        EXPECT_LT(Luminance(p.textDisabled), Luminance(p.text));
    }

    TEST(ImGuiThemeTest, TheStatusRolesAreDistinct) {
        const ImGuiPalette& p = GetImGuiPalette();
        EXPECT_FALSE(SameColour(p.success, p.warning));
        EXPECT_FALSE(SameColour(p.warning, p.error));
        EXPECT_FALSE(SameColour(p.success, p.error));
    }

    TEST(ImGuiThemeTest, TheRolesAndTheSurfacesAreOpaque) {
        const ImGuiPalette& p = GetImGuiPalette();
        for (const ImVec4* role : {&p.windowBg, &p.panelBg, &p.frameBg, &p.raised, &p.border, &p.text, &p.textDisabled, &p.accent, &p.accentHover, &p.accentActive, &p.accentMuted, &p.agent,
                                   &p.modified, &p.axisX, &p.axisY, &p.axisZ, &p.success, &p.warning, &p.error}) {
            EXPECT_FLOAT_EQ(role->w, 1.0f);
        }

        ImGuiStyle style;
        ApplyImGuiTheme(style, 1.0f);
        for (const ImGuiCol colour : {ImGuiCol_Text, ImGuiCol_WindowBg, ImGuiCol_PopupBg, ImGuiCol_FrameBg, ImGuiCol_TitleBg, ImGuiCol_MenuBarBg, ImGuiCol_Button, ImGuiCol_Header, ImGuiCol_Tab,
                                      ImGuiCol_TabSelected, ImGuiCol_DockingEmptyBg, ImGuiCol_CheckMark, ImGuiCol_SliderGrab}) {
            EXPECT_FLOAT_EQ(style.Colors[colour].w, 1.0f) << "colour " << colour;
        }
    }

    TEST(ImGuiThemeTest, TheStyleTakesItsColoursFromThePalette) {
        const ImGuiPalette& p = GetImGuiPalette();
        ImGuiStyle style;
        ApplyImGuiTheme(style, 1.0f);

        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_WindowBg], p.panelBg));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_DockingEmptyBg], p.windowBg));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_FrameBg], p.frameBg));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_Button], p.raised));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_Separator], p.windowBg));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_CheckMark], p.text));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_SliderGrab], p.modified));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_SliderGrabActive], p.accentHover));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_TabSelectedOverline], p.accent));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_Header], p.accentMuted));
        EXPECT_TRUE(SameColour(style.Colors[ImGuiCol_UnsavedMarker], p.warning));
        EXPECT_FLOAT_EQ(style.Colors[ImGuiCol_DockingPreview].x, p.accent.x);
    }

    TEST(ImGuiThemeTest, TheSizesAreLargerThanTheStockOnes) {
        const ImGuiStyle stock;
        ImGuiStyle style;
        ApplyImGuiTheme(style, 1.0f);

        EXPECT_GT(style.FramePadding.y, stock.FramePadding.y);
        EXPECT_GT(style.ItemSpacing.y, stock.ItemSpacing.y);
        EXPECT_GE(style.FrameRounding, 4.0f);
        EXPECT_LE(style.FrameRounding, 6.0f);
    }

    TEST(ImGuiThemeTest, ApplyingTwiceAtTheSameScaleGivesTheSameStyleAsOnce) {
        ImGuiStyle once;
        ApplyImGuiTheme(once, 2.0f);
        ImGuiStyle twice;
        ApplyImGuiTheme(twice, 2.0f);
        ApplyImGuiTheme(twice, 2.0f);

        EXPECT_TRUE(SameSizes(once, twice));
        EXPECT_GT(once.WindowPadding.x, 0.0f);

        ImGuiStyle unscaled;
        ApplyImGuiTheme(unscaled, 1.0f);
        EXPECT_FLOAT_EQ(once.WindowPadding.x, unscaled.WindowPadding.x * 2.0f);
        EXPECT_FLOAT_EQ(once.ScrollbarSize, unscaled.ScrollbarSize * 2.0f);
    }

    TEST(ImGuiThemeTest, AScaleChangeStartsFromTheBaseSizes) {
        ImGuiStyle changed;
        ApplyImGuiTheme(changed, 2.0f);
        ApplyImGuiTheme(changed, 1.0f);
        ImGuiStyle fresh;
        ApplyImGuiTheme(fresh, 1.0f);

        EXPECT_TRUE(SameSizes(changed, fresh));
    }

    TEST(ImGuiThemeTest, TheFontFieldsAreKept) {
        ImGuiStyle style;
        style.FontSizeBase = 14.0f;
        style.FontScaleMain = 1.25f;
        style.FontScaleDpi = 1.5f;

        ApplyImGuiTheme(style, 2.0f);

        EXPECT_FLOAT_EQ(style.FontSizeBase, 14.0f);
        EXPECT_FLOAT_EQ(style.FontScaleMain, 1.25f);
        EXPECT_FLOAT_EQ(style.FontScaleDpi, 1.5f);
    }

    TEST(ImGuiThemeTest, AScaleThatIsNotAScaleCountsAsOne) {
        ImGuiStyle reference;
        ApplyImGuiTheme(reference, 1.0f);

        for (const float scale : {0.0f, -1.0f, kNaN, std::numeric_limits<float>::infinity()}) {
            ImGuiStyle style;
            ApplyImGuiTheme(style, scale);
            EXPECT_TRUE(SameSizes(style, reference)) << "scale " << scale;
        }
    }

    TEST(ImGuiThemeTest, ThePointerProfileIsTheStockLookAndTheTwoArgumentCallIsPointer) {
        ImGuiStyle plain;
        ApplyImGuiTheme(plain, 1.5f);
        ImGuiStyle pointer;
        ApplyImGuiTheme(pointer, 1.5f, ImGuiSizeProfile::Pointer);

        EXPECT_TRUE(SameProfileSizes(plain, pointer));
        EXPECT_FLOAT_EQ(GetImGuiFontFactor(ImGuiSizeProfile::Pointer), 1.0f);
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Pointer);
    }

    TEST(ImGuiThemeTest, TheTouchProfileHasFingerSizedFramesScrollbarsAndGrabs) {
        ImGuiStyle pointer;
        ApplyImGuiTheme(pointer, 1.0f, ImGuiSizeProfile::Pointer);
        ImGuiStyle touch;
        ApplyImGuiTheme(touch, 1.0f, ImGuiSizeProfile::Touch);

        EXPECT_GE(FrameHeight(touch, ImGuiSizeProfile::Touch), 40.0f);
        EXPECT_GE(touch.ScrollbarSize, 20.0f);
        EXPECT_GE(touch.GrabMinSize, 24.0f);
        EXPECT_GT(GetImGuiFontFactor(ImGuiSizeProfile::Touch), 1.0f);
        EXPECT_GT(touch.ItemSpacing.x, pointer.ItemSpacing.x);
        EXPECT_GT(touch.ItemSpacing.y, pointer.ItemSpacing.y);
        EXPECT_GT(touch.ItemInnerSpacing.x, pointer.ItemInnerSpacing.x);
        EXPECT_GT(touch.CellPadding.x, pointer.CellPadding.x);
        EXPECT_GT(touch.CellPadding.y, pointer.CellPadding.y);
        EXPECT_GT(touch.IndentSpacing, pointer.IndentSpacing);
        EXPECT_GT(touch.TouchExtraPadding.x, pointer.TouchExtraPadding.x);
        EXPECT_FLOAT_EQ(touch.FrameRounding, pointer.FrameRounding) << "rounding and colours do not change with the profile";
        EXPECT_TRUE(SameColour(touch.Colors[ImGuiCol_WindowBg], pointer.Colors[ImGuiCol_WindowBg]));
    }

    TEST(ImGuiThemeTest, TheTouchSizesScaleWithTheUiScale) {
        ImGuiStyle one;
        ApplyImGuiTheme(one, 1.0f, ImGuiSizeProfile::Touch);
        ImGuiStyle two;
        ApplyImGuiTheme(two, 2.0f, ImGuiSizeProfile::Touch);

        EXPECT_FLOAT_EQ(two.FramePadding.y, one.FramePadding.y * 2.0f);
        EXPECT_FLOAT_EQ(two.ScrollbarSize, one.ScrollbarSize * 2.0f);
        EXPECT_FLOAT_EQ(two.GrabMinSize, one.GrabMinSize * 2.0f);
        EXPECT_FLOAT_EQ(two.TouchExtraPadding.x, one.TouchExtraPadding.x * 2.0f);
    }

    TEST(ImGuiThemeTest, SwitchingTheProfileBackAndForthLeavesNoTraceOfTheOther) {
        ImGuiStyle once;
        ApplyImGuiTheme(once, 1.5f, ImGuiSizeProfile::Touch);
        ImGuiStyle fresh;
        ApplyImGuiTheme(fresh, 1.5f, ImGuiSizeProfile::Pointer);

        ImGuiStyle style;
        ApplyImGuiTheme(style, 1.5f, ImGuiSizeProfile::Touch);
        ApplyImGuiTheme(style, 1.5f, ImGuiSizeProfile::Pointer);
        EXPECT_TRUE(SameProfileSizes(style, fresh)) << "Pointer after Touch is a fresh Pointer";
        ApplyImGuiTheme(style, 1.5f, ImGuiSizeProfile::Touch);
        EXPECT_TRUE(SameProfileSizes(style, once)) << "Touch, Pointer, Touch is one Touch";
    }

    TEST(ImGuiThemeTest, ATouchTooltipOpensAfterTheLongPressAndAPointerOneKeepsImGuisDefault) {
        const ImGuiStyle stock;
        ImGuiStyle style;
        ApplyImGuiTheme(style, 1.0f, ImGuiSizeProfile::Touch);

        EXPECT_NE(style.HoverFlagsForTooltipMouse & ImGuiHoveredFlags_Stationary, 0);
        EXPECT_NE(style.HoverFlagsForTooltipMouse & ImGuiHoveredFlags_DelayNormal, 0);
        EXPECT_EQ(style.HoverFlagsForTooltipMouse & ImGuiHoveredFlags_DelayShort, 0);
        EXPECT_FLOAT_EQ(style.HoverDelayNormal, kTouchLongPressSeconds);

        ApplyImGuiTheme(style, 1.0f, ImGuiSizeProfile::Pointer);
        EXPECT_EQ(style.HoverFlagsForTooltipMouse, stock.HoverFlagsForTooltipMouse);
        EXPECT_FLOAT_EQ(style.HoverDelayNormal, stock.HoverDelayNormal);
    }

    TEST(ImGuiThemeTest, TheFontFieldsAreKeptInTheTouchProfileToo) {
        ImGuiStyle style;
        style.FontSizeBase = 14.0f;
        style.FontScaleMain = 1.25f;
        style.FontScaleDpi = 1.5f;

        ApplyImGuiTheme(style, 2.0f, ImGuiSizeProfile::Touch);

        EXPECT_FLOAT_EQ(style.FontSizeBase, 14.0f);
        EXPECT_FLOAT_EQ(style.FontScaleMain, 1.25f);
        EXPECT_FLOAT_EQ(style.FontScaleDpi, 1.5f);
    }

}  // namespace BECore::Tests

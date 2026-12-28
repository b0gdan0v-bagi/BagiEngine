#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UILength.h>
#include <BECore/UI/UIRectSpec.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UIWebText.h>

/// What the declarations of an element come to: the values of the properties `UIWebCompiler` takes (`.claude/rules/ui-web.md`)
namespace BECore::UIWebDetail {

    constexpr int kFontWeightNormal = 400;

    inline bool IsOneOf(StringView tag, std::initializer_list<StringView> names) {
        return std::find(names.begin(), names.end(), tag) != names.end();
    }

    /// `-be-text-outline` (width in pixels, colour) and `text-shadow` (offsets in pixels, colour) after parsing
    struct TextOutlineValue {
        float width = 0.0f;
        UIColor color;
    };
    struct TextShadowValue {
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        UIColor color;
    };

    /// A `transition` value: the seconds of each kind of change it names (not set: not named) and the easing of the fade and the slide
    struct TransitionValue {
        Optional<float> fade;                 ///< `opacity`
        Optional<float> transform;            ///< `transform`: the scale and the slide of `-be-transition-scale` / `-be-transition-slide`
        bool transformFirst = false;          ///< `transform` is named before `opacity`: its time is the shared duration
        Optional<float> state;                ///< `background-color`, `color`, `border-color`, `all`: the look of a state
        EaseType ease = EaseType::QuadInOut;  ///< CSS's default easing is `ease`
    };

    /// A value of `overflow`: `Scroll` is `auto` as much as `scroll`
    CORE_ENUM(OverflowMode, uint8_t, Visible, Scroll, Hidden)

    /// What the declarations of one element come to, last one winning. Every field is "not set" until a declaration sets it
    struct Resolved {
        bool displayNone = false;
        bool visibilityHidden = false;
        bool flex = false;
        Optional<float> left;
        Optional<float> right;
        Optional<float> top;
        Optional<float> bottom;
        String anchor;
        Optional<UILength> width;
        Optional<UILength> height;
        Optional<UILength> minWidth;
        Optional<UILength> maxWidth;
        Optional<UILength> minHeight;
        Optional<UILength> maxHeight;
        Optional<float> aspectRatio;
        String objectFit;
        Optional<UIEdges> margin;
        Optional<UIEdges> padding;
        Optional<float> gap;
        Optional<float> flexGrow;
        String flexDirection;
        Optional<bool> wrapChildren;
        String alignItems;
        Optional<UIColor> background;
        String sprite;
        Optional<UIWebText::GradientSpec> gradient;
        Optional<UICorners> cornerRadius;
        Optional<float> borderWidth;
        Optional<UIColor> borderColor;
        bool borderHidden = false;  ///< `border-style: none`
        Optional<UIWebText::BoxShadows> shadows;
        Optional<UIColor> highlight;
        Optional<UIPartShape> partShape;
        Optional<UIEdges> slice;
        Optional<bool> pointerEvents;
        OverflowMode overflow = OverflowMode::Visible;  ///< the shorthand, which drops an earlier `overflow-x` / `overflow-y`
        Optional<OverflowMode> overflowX;
        Optional<OverflowMode> overflowY;
        Optional<UIScrollSnap> scrollSnap;
        Optional<UIScrollBarMode> scrollBar;
        Optional<UIColor> textColor;
        Optional<float> fontSize;
        String fontPath;
        String fontFamily;  ///< a name of the `families` table of TextConfig.xml, which the compiler does not know: a name nobody registered is the label's warning at run time
        Optional<int> fontWeight;
        Optional<TextOutlineValue> textOutline;
        Optional<TextShadowValue> textShadow;
        String textAlign;
        String verticalAlign;
        String textOverflow;
        Optional<bool> textFit;
        Optional<float> minFontSize;
        Optional<bool> wrapText;
        Optional<float> lineHeightRatio;
        Optional<float> lineHeightPixels;
        Optional<UIColor> trackColor;
        Optional<UIColor> fillColor;
        Optional<UIColor> thumbColor;
        Optional<UIColor> iconColor;
        Optional<UIColor> badgeColor;
        Optional<UIColor> dimColor;
        Optional<UIColor> caretColor;
        Optional<UIColor> placeholderColor;
        Optional<UIColor> selectionColor;
        Optional<UIColor> focusColor;
        Optional<UIColor> axisColor;
        Optional<UIColor> gridColor;
        Optional<UIColor> lowColor;
        Optional<UIColor> highColor;
        Optional<float> opacity;
        Optional<TransitionValue> transition;
        Optional<float> transitionScale;
        Optional<Pair<float, float>> transitionSlide;
        Optional<bool> transitionInput;
        /// Set by a handler that applied a value with a caveat (a blurred shadow drawn hard): the check of the declarations reports it, the value still counts
        String note;
    };

    using DeclarationList = Vector<const UICssDeclaration*>;

    CORE_ENUM(ApplyResult, uint8_t, Applied, Ignored, BadValue, UnknownProperty)

    /// Changes @p resolved only when the value is understood
    ApplyResult ApplyDeclaration(Resolved& resolved, const UICssDeclaration& declaration);

    /// The declarations applied in their order
    [[nodiscard]] Resolved Resolve(const DeclarationList& list);

}  // namespace BECore::UIWebDetail

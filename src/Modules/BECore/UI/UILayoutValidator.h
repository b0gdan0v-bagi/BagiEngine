#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasScaler.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIRegions.h>
#include <BECore/UI/UISettings.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What a laid-out canvas can get wrong
    /// OutsideCanvas: an element sticks out of the canvas. OutsideSafeArea: it is inside the canvas but outside the safe area the canvas keeps its content in.
    /// SiblingsOverlap: two children of a stack overlap. TouchTargetTooSmall: an interactive element is smaller than the minimum touch size.
    /// TextDoesNotFit: the content of an element does not fit its rect and the element has no way to cut or shrink it.
    /// OverlapsSceneView: an element of a subtree the caller keeps off the view (`UILayoutValidatorOptions::keepOffView`) lies over the scene's view, where the scene's content is, and not on a bar.
    /// MissingRegion: an element names a region (`UIRectSpec::region`) that the canvas has not published, so it was laid out in its parent's box. OutsideRegion: an element laid out in a
    /// published region sticks out of it. RegionIgnored: a child of a stack or of a popup element, or anything below a scroll view, names a region, which it cannot be laid out in.
    /// OutsideScrollView: an element below a scroll view sticks out of the view across its axis, where no scrolling reaches it.
    CORE_ENUM(UILayoutIssueKind, uint8_t, OutsideCanvas, OutsideSafeArea, SiblingsOverlap, TouchTargetTooSmall, TextDoesNotFit, OverlapsSceneView, MissingRegion, OutsideRegion, RegionIgnored,
              OutsideScrollView)

    struct UILayoutIssue {
        UILayoutIssueKind kind = UILayoutIssueKind::OutsideCanvas;
        PoolString element;  ///< the element at fault
        PoolString other;    ///< SiblingsOverlap: the sibling it overlaps. MissingRegion, OutsideRegion, RegionIgnored: the name of the region. OutsideScrollView: the name of the view
        Rect rect;           ///< the rect of `element`, in canvas units
        /// The element at fault, in the tree that was validated. Valid until that tree is edited: the name is not unique, so compare the pointer (never dereference a kept one) to tell which element
        /// it is.
        const UIElement* source = nullptr;
        PoolString state;  ///< the named state that was forced on when this was found (`UICanvasLayout::ValidateStates`); empty: found with the canvas as it stands
    };

    struct UILayoutValidatorOptions {
        /// The smallest side of an interactive element in window units, as the user sees it (UISettings::minTouchSize)
        float minTouchSize = UISettings::kDefaultMinTouchSize;
        /// Output pixels per window unit, to turn the size of an element on screen into window units
        float pixelDensity = 1.0f;
        /// Names of children of the canvas root that must stay off the scene's view (a row of buttons that belongs on a bar), each with its whole subtree: the first element on
        /// every path of it (the child or a descendant, visible, with a rect) that overlaps `UICanvasResolved::viewBounds` is reported as OverlapsSceneView, and its own
        /// descendants are not looked at. Meant for an `extendToOutput` canvas: on any other canvas `viewBounds` is `bounds`, so everything overlaps. The caller names the
        /// elements (a screen test lists its bar row), the element has no flag of its own. Empty (the default): not checked.
        Vector<PoolString> keepOffView;
        /// Report TextDoesNotFit for a content that is cut or shrunk to its limit too, which by design is no defect: a translator wants to see it
        bool reportCutText = false;
    };

    /**
     * @brief Checks the invariants of a laid-out canvas. Pure: it reads rects and reports, it draws nothing and needs no window.
     *
     * Only visible elements are checked (an element hidden by its style or by an ancestor is skipped, with its subtree), and an element with an
     * empty rect cannot stick out. What is below a scroll view is cut by it and moves, so it is not checked against the canvas, the safe area or the scene's view (the view itself is), only
     * against the sides of its nearest view; the children of a popup are over the whole tree and are checked against the canvas as everywhere. A rect sticking out by less than a hundredth of a unit
     * is not reported (float noise of percent sizes). Every screen the repository ships goes through this on the size matrix (`tests/Common/UILayoutMatrix.h`) and must report nothing.
     *
     * The regions are the canvas's published set (`UICanvasLayout::regions`), the one the layout ran with. A descendant of an element that has a region is checked against the canvas
     * only, not against the region of its ancestor.
     */
    class UILayoutValidator {
    public:
        /// @param root the canvas root, laid out (UITreeLayout::Run) for @p resolved
        /// @param regions the regions the layout ran with (UITreeLayout::Run); the default, none, reports every `region` of the tree as MissingRegion
        [[nodiscard]] static Vector<UILayoutIssue> Validate(const UIElement& root, const UICanvasResolved& resolved, const UILayoutValidatorOptions& options, const UIRegionSet& regions = {});

        /**
         * The shorter side of @p rect (canvas units) on screen, in window units. @p scale turns canvas units into output pixels, @p pixelDensity is output pixels per window unit
         * (0 or less counts as a very small density, so nothing divides by zero)
         */
        [[nodiscard]] static float TouchTargetSize(const Rect& rect, float scale, float pixelDensity);

        /**
         * Whether the TouchTargetSize() of an interactive element is under @p minTouchSize window units. The same float noise as for a rect that sticks out is let through. Which elements
         * are asked is the caller's choice: an empty rect is too small here
         */
        [[nodiscard]] static bool IsTouchTargetTooSmall(const Rect& rect, float scale, float pixelDensity, float minTouchSize);
    };

}  // namespace BECore

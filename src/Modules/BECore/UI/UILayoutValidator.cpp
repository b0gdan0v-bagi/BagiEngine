#include "UILayoutValidator.h"

#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UIWindowLayer.h>

namespace BECore {

    namespace {

        constexpr float kTolerance = 0.01f;
        constexpr float kMinPixelDensity = 1e-3f;

        bool IsInside(const Rect& inner, const Rect& outer) {
            return inner.x >= outer.x - kTolerance && inner.y >= outer.y - kTolerance && inner.x + inner.w <= outer.x + outer.w + kTolerance && inner.y + inner.h <= outer.y + outer.h + kTolerance;
        }

        bool Overlap(const Rect& a, const Rect& b) {
            const float width = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
            const float height = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
            return width > kTolerance && height > kTolerance;
        }

        /// What an element is checked with, as its ancestors leave it
        struct Above {
            bool ignoresSafeArea = false;        ///< a child of the root asked for the whole canvas (`ignoreSafeArea`), and so does everything under it; the flag of a deeper element means nothing
            bool keepsOffView = false;           ///< a named child of the root (`keepOffView`) and everything under it, down to the first element that lies over the view
            bool regionsIgnored = false;         ///< the parent places its children itself (a stack, a popup element), or a scroll view moves them: a `region` does nothing
            bool scrolled = false;               ///< a scroll view is somewhere above
            const UIScrollView* view = nullptr;  ///< the nearest one, when it cuts the element: a popup's children are drawn over the tree, uncut
        };

        class Walker {
        public:
            Walker(const UICanvasResolved& resolved, const UILayoutValidatorOptions& options, const UIRegionSet& regions, Vector<UILayoutIssue>& issues)
                : _resolved(resolved), _options(options), _regions(regions), _issues(issues) {}

            void VisitRoot(const UIElement& root) {
                CheckStackSiblings(root);
                for (const auto& child : root.GetShownChildren()) {
                    Above above;
                    above.ignoresSafeArea = child->ignoreSafeArea;
                    above.keepsOffView = eastl::find(_options.keepOffView.begin(), _options.keepOffView.end(), child->name) != _options.keepOffView.end();
                    above.regionsIgnored = root.layout == UILayoutKind::Stack;
                    Visit(*child, above);
                }
            }

        private:
            void Report(UILayoutIssueKind kind, const UIElement& element, PoolString other = {}) {
                _issues.push_back({kind, element.name, other, element.rect, &element});
            }

            void Visit(const UIElement& element, const Above& above) {
                if (!element.active.visible) {
                    return;
                }

                CheckRegion(element, above.regionsIgnored);

                if (!element.rect.IsEmpty()) {
                    if (above.view) {
                        CheckAcross(element, *above.view);
                    } else if (!IsInside(element.rect, _resolved.bounds)) {
                        Report(UILayoutIssueKind::OutsideCanvas, element);
                    } else if (!above.ignoresSafeArea && !IsInside(element.rect, _resolved.contentBounds)) {
                        Report(UILayoutIssueKind::OutsideSafeArea, element);
                    }
                }

                if (element.IsInteractive() && UILayoutValidator::IsTouchTargetTooSmall(element.rect, _resolved.scale, _options.pixelDensity, _options.minTouchSize)) {
                    Report(UILayoutIssueKind::TouchTargetTooSmall, element);
                }

                const UIContentFit fit = element.CheckContent(element.rect.w, element.rect.h, _resolved.scale);
                if (fit.hasContent && !fit.fits && (!fit.canShrink || _options.reportCutText)) {
                    Report(UILayoutIssueKind::TextDoesNotFit, element);
                }

                if (above.keepsOffView && !above.view && !element.rect.IsEmpty() && Overlap(element.rect, _resolved.viewBounds)) {
                    Report(UILayoutIssueKind::OverlapsSceneView, element);
                    return;
                }

                // The children of a popup are out of flow: a closed one has none to look at, an open one is checked like anything else, and its options are not siblings in a stack
                if (element.HasPopupChildren() && !element.IsPopupOpen()) {
                    return;
                }
                if (!element.HasPopupChildren()) {
                    CheckStackSiblings(element);
                }
                const UIScrollView* scrollView = element.AsScrollView();
                Above below = above;
                below.scrolled = above.scrolled || scrollView;
                below.regionsIgnored = element.layout == UILayoutKind::Stack || element.HasPopupChildren() || below.scrolled;
                below.view = element.HasPopupChildren() ? nullptr : (scrollView ? scrollView : above.view);
                const UIWindowLayer* layer = element.AsWindowLayer();
                for (const auto& child : element.GetShownChildren()) {
                    // The dim of a window layer covers the canvas, past the safe area too, and holds nothing to check
                    if (!layer || child.Get() != layer->GetDim()) {
                        Visit(*child, below);
                    }
                }
            }

            void CheckAcross(const UIElement& element, const UIScrollView& view) {
                const Rect& rect = element.rect;
                Rect reach = view.rect;  // the view across its axis, and wherever the element is along it
                if (view.scrollAxis == UIScrollAxis::Vertical) {
                    reach.y = rect.y;
                    reach.h = rect.h;
                } else {
                    reach.x = rect.x;
                    reach.w = rect.w;
                }
                if (!IsInside(rect, reach)) {
                    Report(UILayoutIssueKind::OutsideScrollView, element, view.name);
                }
            }

            void CheckRegion(const UIElement& element, bool regionsIgnored) {
                const PoolString name = element.active.rect.region;
                if (name.Empty()) {
                    return;
                }
                if (regionsIgnored) {
                    Report(UILayoutIssueKind::RegionIgnored, element, name);
                    return;
                }
                const Rect* region = _regions.Find(name);
                if (!region) {
                    Report(UILayoutIssueKind::MissingRegion, element, name);
                } else if (!element.rect.IsEmpty() && !IsInside(element.rect, *region)) {
                    Report(UILayoutIssueKind::OutsideRegion, element, name);
                }
            }

            void CheckStackSiblings(const UIElement& parent) {
                if (parent.layout != UILayoutKind::Stack) {
                    return;
                }
                const Span<const IntrusivePtr<UIElement>> children = parent.GetShownChildren();
                for (size_t i = 0; i < children.size(); ++i) {
                    const UIElement& first = *children[i];
                    if (!first.active.visible || first.rect.IsEmpty()) {
                        continue;
                    }
                    for (size_t j = i + 1; j < children.size(); ++j) {
                        const UIElement& second = *children[j];
                        if (second.active.visible && !second.rect.IsEmpty() && Overlap(first.rect, second.rect)) {
                            Report(UILayoutIssueKind::SiblingsOverlap, first, second.name);
                        }
                    }
                }
            }

            const UICanvasResolved& _resolved;
            const UILayoutValidatorOptions& _options;
            const UIRegionSet& _regions;
            Vector<UILayoutIssue>& _issues;
        };

    }  // namespace

    Vector<UILayoutIssue> UILayoutValidator::Validate(const UIElement& root, const UICanvasResolved& resolved, const UILayoutValidatorOptions& options, const UIRegionSet& regions) {
        Vector<UILayoutIssue> issues;
        Walker(resolved, options, regions, issues).VisitRoot(root);
        return issues;
    }

    float UILayoutValidator::TouchTargetSize(const Rect& rect, float scale, float pixelDensity) {
        return std::min(rect.w, rect.h) * scale / std::max(pixelDensity, kMinPixelDensity);
    }

    bool UILayoutValidator::IsTouchTargetTooSmall(const Rect& rect, float scale, float pixelDensity, float minTouchSize) {
        return TouchTargetSize(rect, scale, pixelDensity) < minTouchSize - kTolerance;
    }

}  // namespace BECore

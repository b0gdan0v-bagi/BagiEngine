#include "UIElementShapes.h"

#include <BECore/UI/UIRegions.h>

namespace BECore {

    namespace {

        /// Whether @p target is in the subtree of @p node (none when it is not) and whether it or an ancestor names a region the canvas published
        Optional<bool> UnderRegion(const UIRegionSet& regions, const UIElement& node, const UIElement& target, bool inherited) {
            const bool named = inherited || regions.Find(node.active.rect.region) != nullptr;
            if (&node == &target) {
                return named;
            }
            for (const auto& child : node.children) {
                if (const Optional<bool> found = UnderRegion(regions, *child, target, named)) {
                    return found;
                }
            }
            return {};
        }

        bool SameContexts(Span<const UILayoutContext> contexts, const Vector<UILayoutContext>& kept) {
            if (contexts.size() != kept.size()) {
                return false;
            }
            for (size_t i = 0; i < contexts.size(); ++i) {
                if (!(contexts[i] == kept[i])) {
                    return false;
                }
            }
            return true;
        }

    }  // namespace

    UILayoutContext UIElementShapes::ContextFor(const UILayoutContext& live, const PreviewDevice& device, bool landscape) {
        UILayoutContext context = live;
        const float portraitWidth = static_cast<float>(device.width);
        const float portraitHeight = static_cast<float>(device.height);
        context.outputWidth = landscape ? portraitHeight : portraitWidth;
        context.outputHeight = landscape ? portraitWidth : portraitHeight;
        context.pixelDensity = 1.0f;
        context.safeArea = UIPreview::SimulatedSafeArea(SafeAreaSimulation::Device, &device, context.outputWidth, context.outputHeight);
        return context;
    }

    Optional<Rect> UIElementShapes::FitToImage(const Rect& rect, const UILayoutContext& shape, float imageWidth, float imageHeight) {
        if (shape.outputWidth <= 0.0f || shape.outputHeight <= 0.0f || imageWidth <= 0.0f || imageHeight <= 0.0f) {
            return std::nullopt;
        }
        const float scaleX = imageWidth / shape.outputWidth;
        const float scaleY = imageHeight / shape.outputHeight;
        return Rect{rect.x * scaleX, rect.y * scaleY, rect.w * scaleX, rect.h * scaleY};
    }

    void UIElementShapes::Collect(UICanvasLayout& canvas, const UIElement& element, Span<const UILayoutContext> contexts, UIElementShapesResult& result) {
        UIElementShapesScratch scratch;
        Collect(canvas, element, contexts, result, scratch);
    }

    void UIElementShapes::Collect(UICanvasLayout& canvas, const UIElement& element, Span<const UILayoutContext> contexts, UIElementShapesResult& result, UIElementShapesScratch& scratch) {
        result.rects.assign(contexts.size(), Optional<Rect>{});
        result.approximate = false;
        if (contexts.empty() || !canvas.HasLayout() || !canvas.root || canvas.params.space != CanvasSpace::Screen || !UnderRegion(canvas.regions, *canvas.root, element, false)) {
            return;
        }

        UICanvasLayout::Probe probe(canvas, scratch.transitions);
        for (size_t i = 0; i < contexts.size(); ++i) {
            probe.Lay(contexts[i]);
            UIPreviewOverlay::ElementMarks(canvas, scratch.marks);
            for (const ElementMark& mark : scratch.marks) {
                if (mark.element == &element) {
                    result.rects[i] = mark.rect;
                    break;
                }
            }
            result.approximate = result.approximate || *UnderRegion(canvas.regions, *canvas.root, element, false);
        }
    }

    const UIElementShapesResult& UIElementShapesCache::Get(UICanvasLayout& canvas, const UIElement& element, Span<const UILayoutContext> contexts) {
        if (contexts.empty()) {
            Reset();
            return _result;
        }
        if (!_hasResult || _canvas != &canvas || _element != &element || _layoutRuns != canvas.GetLayoutRuns() || !SameContexts(contexts, _contexts)) {
            UIElementShapes::Collect(canvas, element, contexts, _result, _scratch);
            _canvas = &canvas;
            _element = &element;
            _layoutRuns = canvas.GetLayoutRuns();
            _contexts.assign(contexts.begin(), contexts.end());
            _hasResult = true;
            ++_probeRuns;
        }
        return _result;
    }

    void UIElementShapesCache::Reset() {
        _result.rects.clear();
        _result.approximate = false;
        _canvas = nullptr;
        _element = nullptr;
        _hasResult = false;
    }

}  // namespace BECore

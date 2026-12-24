#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UITransition.h>

namespace BECore {

    /// The pivot a transition scales about
    [[nodiscard]] inline Vec2 CentreOf(const Rect& rect) {
        return {rect.x + rect.w * 0.5f, rect.y + rect.h * 0.5f};
    }

    /// What a transition does to what is drawn from now on: the view transform composed with the scale and the slide about @p pivot, and the opacity multiplied by the progress. The caller
    /// keeps both and puts them back
    inline void ApplyTransition(IRenderer& renderer, const UITransition::Evaluated& evaluated, Vec2 pivot) {
        renderer.SetViewTransform(UITransition::Compose(renderer.GetViewTransform(), pivot, evaluated));
        renderer.SetOpacity(renderer.GetOpacity() * IRenderer::ClampOpacity(evaluated.opacity));
    }

    /// ApplyTransition() for a scope: what is drawn inside it, then both are put back
    class ScopedTransitionDraw {
    public:
        ScopedTransitionDraw(IRenderer& renderer, const UITransition::Evaluated& evaluated, Vec2 pivot) : _renderer(renderer), _view(renderer.GetViewTransform()), _opacity(renderer.GetOpacity()) {
            ApplyTransition(_renderer, evaluated, pivot);
        }
        ~ScopedTransitionDraw() {
            _renderer.SetViewTransform(_view);
            _renderer.SetOpacity(_opacity);
        }

        ScopedTransitionDraw(const ScopedTransitionDraw&) = delete;
        ScopedTransitionDraw& operator=(const ScopedTransitionDraw&) = delete;

    private:
        IRenderer& _renderer;
        ViewTransform _view;
        float _opacity;
    };

}  // namespace BECore

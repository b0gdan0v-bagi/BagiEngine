#include "UIDocumentPreview.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIThemes.h>

namespace BECore {

    namespace {

        constexpr StringView kNotLoaded = "The screen could not be loaded; the log says why";
        constexpr StringView kReadWithErrors = "The screen was read with errors and shows what could be read; the log says why";

        /// Behind the screen. Opaque: ImGui blends the target over the window, which would darken the soft edges of a target with alpha
        constexpr Color kBackground{30, 30, 34, 255};

        /// A time after the end of every transition run of the preview, which all start at 0
        constexpr double kSettledTime = 1.0e9;

    }  // namespace

    UIDocumentPreview::UIDocumentPreview(PoolString path) : _path(path) {}

    void UIDocumentPreview::Reload() {
        _screen.reset();
        _problem = {};
        _read = false;
    }

    void UIDocumentPreview::ReleaseTarget() {
        _target.Reset();
        _targetWidth = 0;
    }

    void UIDocumentPreview::Read() {
        _read = true;
        ++_readCount;
        const auto document = CoreManager::GetResourceManager().Load<UIDocument>(_path.ToStringView());
        if (!document || document->GetState() != ResourceState::Loaded) {
            _problem = kNotLoaded;
            return;
        }
        UIScreenContent content;
        _problem = document->Instantiate(content) ? StringView() : kReadWithErrors;
        _screen = MakeUnique<Screen>();
        _screen->layout.root->children = std::move(content.elements);
        _screen->layout.variants = std::move(content.variants);
    }

    const IRenderTarget* UIDocumentPreview::Render(IRenderer& renderer) {
        if (!_read) {
            Read();
        }
        if (!_screen) {
            return nullptr;
        }
        if (_targetWidth != GetWidth() || _rendererId != renderer.GetId()) {
            ReleaseTarget();
            _target = renderer.CreateRenderTarget(GetWidth(), GetHeight());
            _targetWidth = GetWidth();
            _rendererId = renderer.GetId();
        }
        if (!_target) {
            return nullptr;
        }
        Draw(renderer);
        return _target.Get();
    }

    void UIDocumentPreview::Draw(IRenderer& renderer) {
        Screen& screen = *_screen;
        const UILayoutContext context = CoreManager::GetUIEnvironment().MakeContext(nullptr, static_cast<float>(GetWidth()), static_cast<float>(GetHeight()));
        // The runs a layout starts are ended at once, and a second layout lets go of what was leaving
        if (screen.layout.Update(context) && screen.layout.AdvanceTransitions(kSettledTime)) {
            screen.layout.Update(context);
        }
        if (screen.listedRuns != screen.layout.GetLayoutRuns()) {
            screen.drawList.Rebuild(*screen.layout.root);
            screen.listedRuns = screen.layout.GetLayoutRuns();
        }

        renderer.Clear(kBackground);  // names the colour of the pass, so before the target is set
        renderer.SetRenderTarget(_target.Get());
        const ViewTransform view = renderer.GetViewTransform();
        const float opacity = renderer.GetOpacity();
        renderer.SetViewTransform(screen.layout.GetResolved().transform);
        renderer.SetOpacity(1.0f);
        screen.drawList.Draw(renderer, kSettledTime, CoreManager::GetUIThemes());
        renderer.SetViewTransform(view);
        renderer.SetOpacity(opacity);
        renderer.UnsetRenderTarget();
    }

}  // namespace BECore

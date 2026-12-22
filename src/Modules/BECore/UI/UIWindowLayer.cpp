#include "UIWindowLayer.h"

#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UIWindows.h>
#include <EASTL/algorithm.h>
#include <Generated/UIWindowLayer.gen.hpp>

namespace BECore {

    namespace {

        struct Ids {
            static constexpr auto dim = "WindowDim"_intern;
        };

        /// Forgets where the transition of @p element is: its next `Sync` snaps to the state it finds
        void SnapTransition(UIElement& element) {
            if (UITransitionComponent* transition = element.GetComponent<UITransitionComponent>()) {
                transition->run = {};
                transition->held = false;
            }
        }

        /// The next layout shows @p element from hidden again, wherever its run stands
        void RestartShow(UIElement& element, double now) {
            SnapTransition(element);
            if (UITransitionComponent* transition = element.GetComponent<UITransitionComponent>()) {
                transition->run.Sync(false, now, transition->MakeSpec());
            }
        }

    }  // namespace

    void UIWindowLayer::ArrangeWindows(const UIWindows& windows, bool editing, double now) {
        MakeDim();
        FollowChildren();

        _opened.clear();
        for (const UIOpenWindow& open : windows.GetStack()) {
            if (UIElement* child = FindChild(open.window)) {
                _opened.push_back({IntrusivePtr<UIElement>(child), open.serial, true});
            }
        }
        if (_opened.empty() && editing) {
            if (UIElement* child = FindChild(preview)) {
                _opened.push_back({IntrusivePtr<UIElement>(child), 0, true});
            }
        }

        Reorder(editing, now);
        for (const Window& window : _windows) {
            if (!window.open) {
                window.element->active.visible = false;
            }
        }
        PlaceDim(editing);
    }

    void UIWindowLayer::Reorder(bool editing, double now) {
        bool closedAny = false;
        for (Window& window : _windows) {
            const auto found = eastl::find_if(_opened.begin(), _opened.end(), [&window](const Window& open) { return open.element == window.element; });
            const bool open = found != _opened.end();
            window.keepsPlace = window.open && open && found->serial == window.serial;
            const bool reopened = window.open && open && !window.keepsPlace;  // closed and opened again with no layout between
            if (editing && (reopened || window.open != open)) {
                SnapTransition(*window.element);
            } else if (reopened) {
                RestartShow(*window.element, now);
            }
            if (window.open && !open && !closedAny) {
                _dimAnchor = window.element;  // the lowest of those that close together
                closedAny = true;
            }
            window.open = open;
        }

        _reordered.clear();
        size_t next = 0;
        for (const Window& window : _windows) {
            if (!window.open) {
                _reordered.push_back(window);
            } else if (window.keepsPlace) {
                _reordered.push_back(_opened[next++]);
            }
        }
        _reordered.insert(_reordered.end(), _opened.begin() + static_cast<ptrdiff_t>(next), _opened.end());
        _windows.swap(_reordered);
        _reordered.clear();
        _opened.clear();
    }

    void UIWindowLayer::PlaceDim(bool editing) {
        const UIElement* top = nullptr;
        for (const Window& window : _windows) {
            if (window.open && window.element->active.visible) {
                top = window.element.Get();
            }
        }
        const bool dimmed = top != nullptr;
        if (editing && dimmed != _dimmed) {
            SnapTransition(*_dim);
        }
        _dimmed = dimmed;
        _dim->active = _dim->style;
        _dim->active.visible = dimmed;

        const UIElement* above = dimmed ? top : _dimAnchor.Get();
        _shown.clear();
        for (const Window& window : _windows) {
            if (window.element.Get() == above) {
                _shown.push_back(_dim);
            }
            _shown.push_back(window.element);
        }
        if (_shown.size() == _windows.size()) {
            _shown.insert(_shown.begin(), _dim);
        }
    }

    void UIWindowLayer::CoverBounds(const Rect& bounds) {
        // An empty rect is a dim that is not there: a hidden one, or one under a hidden element
        if (_dim && !_dim->rect.IsEmpty()) {
            _dim->rect = bounds;
        }
    }

    bool UIWindowLayer::IsClosed(const UIElement& window) const {
        return eastl::any_of(_windows.begin(), _windows.end(), [&window](const Window& own) { return own.element.Get() == &window && !own.open; });
    }

    void UIWindowLayer::ApplyTheme(UIThemes& themes) {
        UIElement::ApplyTheme(themes);
        themes.Resolve(dimColor);
    }

    void UIWindowLayer::MakeDim() {
        if (!_dim) {
            _dim = New<UIElement>();
            _dim->name = Ids::dim;
            _dim->blocksInput = true;
            _dim->style.rect.anchor = UIAnchor::Stretch;
            _dim->AddComponent<UITransitionComponent>();
        }
        _dim->color = dimColor;
        _dim->ResetTheme();  // the colour may be another token by now
        _dim->GetComponent<UITransitionComponent>()->duration = std::max(dimFade, 0.0f);
    }

    void UIWindowLayer::FollowChildren() {
        const auto isChild = [this](const Window& window) { return eastl::find(children.begin(), children.end(), window.element) != children.end(); };
        _windows.erase(eastl::remove_if(_windows.begin(), _windows.end(), [&isChild](const Window& window) { return !isChild(window); }), _windows.end());
        for (const auto& child : children) {
            const bool known = eastl::any_of(_windows.begin(), _windows.end(), [&child](const Window& window) { return window.element == child; });
            if (!known) {
                _windows.push_back({child});
            }
        }
    }

    UIElement* UIWindowLayer::FindChild(PoolString id) const {
        if (id.Empty()) {
            return nullptr;
        }
        const auto found = eastl::find_if(children.begin(), children.end(), [id](const auto& child) { return child->name == id; });
        return found != children.end() ? found->Get() : nullptr;
    }

}  // namespace BECore

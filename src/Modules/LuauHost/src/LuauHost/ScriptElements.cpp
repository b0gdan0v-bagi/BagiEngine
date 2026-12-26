#include "ScriptElements.h"

#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scripting/IScriptObject.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// Through the authored children, as the lookup by name goes
        bool IsBelow(const UIElement& from, const UIElement& searched) {
            return eastl::any_of(from.children.begin(), from.children.end(), [&searched](const IntrusivePtr<UIElement>& child) { return child.Get() == &searched || IsBelow(*child, searched); });
        }

    }  // namespace

    /// An element of a canvas, or a component of one, as a script holds it: there while it is in the tree of a canvas of a live node
    class ScriptElementObject final : public IScriptObject {
    public:
        ScriptElementObject(UICanvasComponent& canvas, UIElement& element, UIComponent* component) : _component(component) {
            Found(canvas, element);
        }

        /// It was just found there: code may have moved it to another canvas or element
        void Found(UICanvasComponent& canvas, UIElement& element) {
            _canvas = IntrusivePtr<UICanvasComponent>(&canvas);
            _element = IntrusivePtr<UIElement>(&element);
            _revision = canvas.GetLayout().GetEditRevision();
            _there = true;
        }

        TypedRef Resolve() override {
            const SceneNode* const node = _canvas->TryGetNode();
            if (node == nullptr || node->TryGetScene() == nullptr || node->IsPendingRemoval()) {
                return {};
            }
            // Asked at every access, so the tree is walked only after an edit of it
            if (const uint64_t revision = _canvas->GetLayout().GetEditRevision(); revision != _revision) {
                _revision = revision;
                _there = IsInTree();
            }
            if (!_there) {
                return {};
            }
            return _component ? TypedRef::Of(*_component) : TypedRef::Of(*_element);
        }

        void OnWritten(StringView /*field*/) override {
            // The canvas is told as by a path write through it, whatever the field of the element
            _canvas->OnPropertyWritten("elements");
        }

        [[nodiscard]] UICanvasComponent& Canvas() const {
            return *_canvas;
        }

        [[nodiscard]] UIElement& Element() const {
            return *_element;
        }

    private:
        [[nodiscard]] bool IsInTree() const {
            return IsBelow(_canvas->GetRoot(), *_element) && (!_component || eastl::find(_element->components.begin(), _element->components.end(), _component) != _element->components.end());
        }

        IntrusivePtr<UICanvasComponent> _canvas;
        IntrusivePtr<UIElement> _element;
        /// Null for the element itself
        IntrusivePtr<UIComponent> _component;
        uint64_t _revision = 0;
        bool _there = false;
    };

    ScriptElements::ScriptElements(ScriptHost& host) : _host(host) {}

    ScriptElements::~ScriptElements() = default;

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptElements::Find(SceneNode& node, StringView name) {
        const IntrusivePtr<UICanvasComponent> canvas = node.GetComponent<UICanvasComponent>();
        // Found, never interned: a script could fill the pool with names that no element has
        const Optional<PoolString> known = PoolString::Find(name);
        if (!canvas || !known || known->Empty()) {
            return Optional<ScriptHandle>{};
        }
        // The root is the canvas itself, not an element of its screen
        for (const IntrusivePtr<UIElement>& child : canvas->GetRoot().children) {
            if (UIElement* const element = child->FindByName(*known)) {
                auto handle = HandleOf(*element, *canvas, *element, nullptr);
                if (!handle) {
                    return std::unexpected(std::move(handle.error()));
                }
                return Optional<ScriptHandle>(*handle);
            }
        }
        return Optional<ScriptHandle>{};
    }

    std::expected<Optional<ScriptHandle>, ScriptError> ScriptElements::ComponentOf(ScriptHandle element, StringView type) {
        if (const auto live = _host.TypeOf(element); !live) {
            return std::unexpected(live.error());
        }
        const auto found = _elementsBySlot.find(element.slot);
        if (found == _elementsBySlot.end()) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, String("`component` is asked of a UI element: element:component(type)")});
        }
        const ScriptElementObject& owner = *found->second;
        for (const IntrusivePtr<UIComponent>& component : owner.Element().components) {
            if (component->GetTypeMeta().typeName == type) {
                auto handle = HandleOf(*component, owner.Canvas(), owner.Element(), component.Get());
                if (!handle) {
                    return std::unexpected(std::move(handle.error()));
                }
                return Optional<ScriptHandle>(*handle);
            }
        }
        return Optional<ScriptHandle>{};
    }

    void ScriptElements::Clear() {
        _elementsBySlot.clear();
        // Taken out first: what dies here finds no entry of its own
        const auto followed = std::exchange(_followed, {});
        for (const auto& [key, entry] : followed) {
            (void)_host.Detach(entry.handle);
        }
    }

    std::expected<ScriptHandle, ScriptError> ScriptElements::HandleOf(const RefCounted& key, UICanvasComponent& canvas, UIElement& element, UIComponent* component) {
        if (const auto found = _followed.find(&key); found != _followed.end()) {
            found->second.object->Found(canvas, element);
            return found->second.handle;
        }
        if (_followed.size() >= _pruneAt) {
            Prune();
        }
        IntrusivePtr<ScriptElementObject> object = New<ScriptElementObject>(canvas, element, component);
        const auto handle = _host.Follow(object, true);
        if (handle) {
            if (component == nullptr) {
                _elementsBySlot[handle->slot] = object.Get();
            }
            _followed[&key] = Followed{*handle, std::move(object)};
        }
        return handle;
    }

    void ScriptElements::Prune() {
        for (auto it = _followed.begin(); it != _followed.end();) {
            if (it->second.object->Resolve()) {
                ++it;
                continue;
            }
            _elementsBySlot.erase(it->second.handle.slot);
            (void)_host.Detach(it->second.handle);
            it = _followed.erase(it);
        }
        _pruneAt = std::max(kMinPruneSize, _followed.size() * 2);
    }

}  // namespace BECore

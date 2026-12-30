#include "ComponentEditState.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The elements and UI components below @p parent
        size_t CountBelow(const UIElement& parent) {
            size_t count = 0;
            for (const IntrusivePtr<UIElement>& child : parent.children) {
                if (child) {
                    count += 1 + CountBelow(*child);
                    count += eastl::count_if(child->components.begin(), child->components.end(), [](const IntrusivePtr<UIComponent>& part) { return static_cast<bool>(part); });
                }
            }
            return count;
        }

    }  // namespace

    bool ComponentEditState::IsTreeField(const FieldRef& field) {
        const uint64_t owner = field.owner->Hash();
        if (owner == UIElement::GetStaticTypeMeta().typeHash) {
            return field.field->name == "children" || field.field->name == "components";
        }
        return owner == UICanvasComponent::GetStaticTypeMeta().typeHash && field.field->name == "elements";
    }

    void ComponentEditState::CaptureObject(UIElement* element, UIComponent* part, const TypedRef& object) {
        // The slots are reused, with the states in them, which keep the texts of fields that did not move
        if (_objectCount == _objects.size()) {
            _objects.emplace_back();
        }
        Object& slot = _objects[_objectCount++];
        slot.element = IntrusivePtr<UIElement>(element);
        slot.part = IntrusivePtr<UIComponent>(part);
        slot.path = _path;
        slot.name = element != nullptr ? element->name : PoolString{};
        slot.rect = element != nullptr ? element->style.rect : UIRectSpec{};
        slot.state.Capture(object, _layouts);
    }

    void ComponentEditState::CaptureChildren(UIElement& parent) {
        for (size_t i = 0; i < parent.children.size(); ++i) {
            UIElement* const child = parent.children[i].Get();
            if (child == nullptr) {
                continue;
            }
            _path.push_back(static_cast<uint32_t>(i));
            CaptureObject(child, nullptr, TypedRef::Of(*child));
            for (const IntrusivePtr<UIComponent>& part : child->components) {
                if (part) {
                    CaptureObject(child, part.Get(), TypedRef::Of(*part));
                }
            }
            CaptureChildren(*child);
            _path.pop_back();
        }
    }

    void ComponentEditState::Capture(IComponent& component) {
        _component = &component;
        _objectCount = 0;
        _path.clear();
        CaptureObject(nullptr, nullptr, TypedRef::Of(component));
        if (UICanvasComponent* const canvas = component.Cast<UICanvasComponent>()) {
            CaptureChildren(canvas->GetRoot());
        }
        // Slots left over would keep removed elements alive
        _objects.resize(_objectCount);
    }

    void ComponentEditState::Release() {
        _component = nullptr;
        for (Object& object : _objects) {
            object.element.Reset();
            object.part.Reset();
        }
    }

    PoolString ComponentEditState::FindElementName(const UIElementPath& path) const {
        const auto found = eastl::find_if(_objects.begin(), _objects.end(), [&](const Object& object) { return object.element && !object.part && object.path == path; });
        return found != _objects.end() ? found->name : PoolString{};
    }

    bool ComponentEditState::Holds(const UIElement& element, StringView part) const {
        return eastl::any_of(_objects.begin(), _objects.end(), [&element, part](const Object& object) { return object.Is(element, part); });
    }

    bool ComponentEditState::HoldsAt(const UIElement& element, const UIElementPath& path, StringView part) const {
        return eastl::any_of(_objects.begin(), _objects.end(), [&](const Object& object) { return object.Is(element, part) && object.path == path; });
    }

    bool ComponentEditState::Object::Is(const UIElement& other, StringView partType) const {
        return element.Get() == &other && (part ? part->GetTypeMeta().typeName == partType : partType.empty());
    }

    ComponentEdit ComponentEditState::Diff(IComponent& component) const {
        ComponentEdit edit;
        ASSERT(&component == _component, "Diff of a component that was not captured");
        if (&component != _component) {
            return edit;
        }
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        bool sourceWritten = false;
        for (const Object& object : _objects) {
            UIElement* const element = object.element.Get();
            if (element != nullptr) {
                const bool inPlace = FindElementAt(canvas->GetRoot(), object.path) == element &&
                                     (!object.part || eastl::find(element->components.begin(), element->components.end(), object.part) != element->components.end());
                if (!inPlace) {
                    edit.elementTreeChanged = true;
                    continue;
                }
            }
            const TypedRef live = object.part ? TypedRef::Of(*object.part) : element != nullptr ? TypedRef::Of(*element) : TypedRef::Of(component);
            for (ReflectedFieldChange& field : object.state.Diff(live)) {
                EditedField change{{}, {}, field.field, eastl::move(field.before), eastl::move(field.after)};
                if (element != nullptr) {
                    // The walk keeps an element and its UI components together, so a listed element is the last one
                    if (edit.elements.empty() || edit.elements.back().path != object.path) {
                        edit.elements.push_back({object.path, object.name, element->name, object.rect, element->style.rect});
                    }
                    change.element = edit.elements.size() - 1;
                    if (object.part) {
                        change.part = object.part->GetTypeMeta().typeName;
                    }
                }
                sourceWritten = sourceWritten || (canvas != nullptr && element == nullptr && field.field->name == "source");
                edit.fields.push_back(eastl::move(change));
            }
        }
        // Every captured object that stayed is another one of those there now, so a larger number means new ones
        if (canvas != nullptr && 1 + CountBelow(canvas->GetRoot()) != _objects.size()) {
            edit.elementTreeChanged = true;
        }
        // A written source swaps the elements of the screen file for those of another, which writing it back takes back
        if (sourceWritten) {
            edit.elementTreeChanged = false;
        }
        return edit;
    }

}  // namespace BECore

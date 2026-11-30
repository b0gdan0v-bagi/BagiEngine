#include "ComponentEditState.h"

#include <BECore/Reflection/HashSerializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The fields that hold the tree of a canvas, which is captured object by object
        bool IsTreeField(const FieldRef& field) {
            const uint64_t owner = field.owner->Hash();
            if (owner == UIElement::GetStaticTypeMeta().typeHash) {
                return field.field->name == "children" || field.field->name == "components";
            }
            return owner == UICanvasComponent::GetStaticTypeMeta().typeHash && field.field->name == "elements";
        }

        uint64_t HashOf(const FieldRef& field, const TypedRef& object) {
            HashSerializer hash;
            field.field->save(FieldOwner(object, field), hash);
            return hash.Hash();
        }

        String TextOf(const FieldRef& field, const TypedRef& object) {
            XmlSerializer saved;
            field.field->save(FieldOwner(object, field), saved);
            return saved.SaveToString();
        }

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

    const Vector<FieldRef>& ComponentEditState::LayoutOf(const TypeInfo& type) {
        if (const auto found = _layouts.find(type.Hash()); found != _layouts.end()) {
            return *found->second;
        }
        UniquePtr<Vector<FieldRef>> layout = MakeUnique<Vector<FieldRef>>();
        for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(type)) {
            if (field.field->save != nullptr && field.field->load != nullptr && !IsTreeField(field)) {
                layout->push_back(field);
            }
        }
        return *_layouts.emplace(type.Hash(), eastl::move(layout)).first->second;
    }

    void ComponentEditState::CaptureObject(UIElement* element, UIComponent* part, const TypedRef& object) {
        // The slots are reused, with the texts in them: a field that saves what the slot holds keeps its text
        if (_objectCount == _objects.size()) {
            _objects.emplace_back();
        }
        Object& slot = _objects[_objectCount++];
        slot.element = IntrusivePtr<UIElement>(element);
        slot.part = IntrusivePtr<UIComponent>(part);
        slot.path = _path;
        slot.name = element != nullptr ? element->name : PoolString{};
        slot.rect = element != nullptr ? element->style.rect : UIRectSpec{};
        slot.layout = object ? &LayoutOf(*object.type) : nullptr;
        slot.fields.resize(slot.layout != nullptr ? slot.layout->size() : 0);
        for (size_t i = 0; i < slot.fields.size(); ++i) {
            const FieldRef& ref = (*slot.layout)[i];
            Field& field = slot.fields[i];
            const uint64_t hash = HashOf(ref, object);
            if (field.desc != ref.field || field.hash != hash) {
                field = {ref.field, hash, TextOf(ref, object)};
            }
        }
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

    ComponentEdit ComponentEditState::Diff(IComponent& component) const {
        ComponentEdit edit;
        ASSERT(&component == _component, "Diff of a component that was not captured");
        if (&component != _component) {
            return edit;
        }
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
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
            for (size_t i = 0; i < object.fields.size(); ++i) {
                const FieldRef& ref = (*object.layout)[i];
                const Field& captured = object.fields[i];
                if (HashOf(ref, live) == captured.hash) {
                    continue;
                }
                EditedField change{{}, {}, ref.field, captured.text, TextOf(ref, live)};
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
                edit.fields.push_back(eastl::move(change));
            }
        }
        // Every captured object that stayed is another one of those there now, so a larger number means new ones
        if (canvas != nullptr && 1 + CountBelow(canvas->GetRoot()) != _objects.size()) {
            edit.elementTreeChanged = true;
        }
        return edit;
    }

}  // namespace BECore

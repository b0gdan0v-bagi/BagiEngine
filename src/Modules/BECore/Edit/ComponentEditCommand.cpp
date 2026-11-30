#include "ComponentEditCommand.h"

#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kEnabledField = "enabled";
        constexpr StringView kElementsField = "elements";
        constexpr size_t kInlineElements = 4;
        constexpr size_t kInlineHooks = 8;

        /// The object that has the field of @p change; empty when there is none. @p elements are those of the edit as found, null for a missing one
        TypedRef TargetOf(IComponent& component, const EditedField& change, Span<UIElement* const> elements) {
            if (!change.element) {
                return TypedRef::Of(component);
            }
            UIElement* const element = elements[*change.element];
            if (element == nullptr) {
                return {};
            }
            if (change.part.empty()) {
                return TypedRef::Of(*element);
            }
            for (const IntrusivePtr<UIComponent>& part : element->components) {
                if (part && part->GetTypeMeta().typeName == change.part) {
                    return TypedRef::Of(*part);
                }
            }
            return {};
        }

        bool Succeeded(const XmlDeserializer& reader) {
            if (reader.HasErrors()) {
                LogDeserializeErrors("ComponentEditCommand", reader);
                return false;
            }
            return true;
        }

        bool LoadField(const TypedRef& target, const FieldDesc& field, const String& text) {
            for (const FieldRef& ref : TypeRegistry::GetInstance().AllFields(*target.type)) {
                if (ref.field == &field) {
                    XmlDeserializer reader;
                    if (reader.LoadFromString(text)) {
                        field.load(FieldOwner(target, ref), reader);
                    }
                    return Succeeded(reader);
                }
            }
            return false;
        }

        /// `enabled` is written through the setter, which tells the component; the flag itself would not
        bool LoadEnabled(IComponent& component, const String& text) {
            XmlDeserializer reader;
            bool enabled = component.IsEnabled();
            if (reader.LoadFromString(text)) {
                Ser::Load(reader, enabled, kEnabledField);
            }
            if (!Succeeded(reader)) {
                return false;
            }
            component.SetEnabled(enabled);
            return true;
        }

    }  // namespace

    ComponentEditCommand::ComponentEditCommand(const ComponentAddress& address, ComponentEdit edit) : _address(address), _edit(eastl::move(edit)) {}

    bool ComponentEditCommand::Apply(IComponent& component, EditSide side) const {
        if (component.GetTypeMeta().typeName != _address.type) {
            return false;
        }
        // Every element is found before the first write, which may rename one
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        SmallVector<UIElement*, kInlineElements> elements;
        for (const EditedElement& edited : _edit.elements) {
            UIElement* const found = canvas != nullptr ? FindElementAt(canvas->GetRoot(), edited.path) : nullptr;
            const PoolString expected = side == EditSide::Before ? edited.nameAfter : edited.nameBefore;
            elements.push_back(found != nullptr && found->name == expected ? found : nullptr);
        }

        bool applied = true;
        bool wroteElements = false;
        const EditedField* enabled = nullptr;
        SmallVector<StringView, kInlineHooks> written;
        for (const EditedField& change : _edit.fields) {
            if (!change.element && change.field->name == kEnabledField) {
                enabled = &change;
                continue;
            }
            const TypedRef target = TargetOf(component, change, {elements.data(), elements.size()});
            if (!target || !LoadField(target, *change.field, side == EditSide::Before ? change.before : change.after)) {
                applied = false;
            } else if (change.element) {
                wroteElements = true;
                // A theme token that was read has no colour until the element resolves it again
                elements[*change.element]->ResetTheme();
            } else {
                written.push_back(change.field->name);
            }
        }
        if (enabled != nullptr) {
            if (LoadEnabled(component, side == EditSide::Before ? enabled->before : enabled->after)) {
                written.push_back(kEnabledField);
            } else {
                applied = false;
            }
        }
        for (const StringView field : written) {
            component.OnPropertyWritten(field);
        }
        if (wroteElements) {
            component.OnPropertyWritten(kElementsField);
        }
        return applied;
    }

    size_t ComponentEditCommand::AbsorbElement(const EditedElement& newer) {
        for (size_t i = 0; i < _edit.elements.size(); ++i) {
            EditedElement& older = _edit.elements[i];
            // The name too: an element that only came to the path in between is another one, and keeps its own sides
            if (older.path == newer.path && older.nameAfter == newer.nameBefore) {
                older.nameAfter = newer.nameAfter;
                older.rectAfter = newer.rectAfter;
                return i;
            }
        }
        _edit.elements.push_back(newer);
        return _edit.elements.size() - 1;
    }

    bool ComponentEditCommand::Absorb(IEditCommand& newer) {
        auto* const other = dynamic_cast<ComponentEditCommand*>(&newer);
        if (other == nullptr || other->_address != _address) {
            return false;
        }
        SmallVector<size_t, kInlineElements> elements;
        for (const EditedElement& element : other->_edit.elements) {
            elements.push_back(AbsorbElement(element));
        }
        for (EditedField& change : other->_edit.fields) {
            if (change.element) {
                change.element = elements[*change.element];
            }
            const auto older = eastl::find_if(_edit.fields.begin(), _edit.fields.end(),
                                              [&](const EditedField& field) { return field.element == change.element && field.part == change.part && field.field == change.field; });
            if (older != _edit.fields.end()) {
                older->after = eastl::move(change.after);
            } else {
                _edit.fields.push_back(eastl::move(change));
            }
        }
        _edit.fields.erase(eastl::remove_if(_edit.fields.begin(), _edit.fields.end(), [](const EditedField& field) { return field.before == field.after; }), _edit.fields.end());
        _edit.elementTreeChanged = _edit.elementTreeChanged || other->_edit.elementTreeChanged;
        return true;
    }

}  // namespace BECore

#include "ComponentEditCommand.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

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

        /// `enabled` is written through the setter, which tells the component; the flag itself would not
        bool LoadEnabled(IComponent& component, const String& text) {
            XmlDeserializer reader;
            bool enabled = component.IsEnabled();
            if (reader.LoadFromString(text)) {
                Ser::Load(reader, enabled, IComponent::kEnabledFieldName);
            }
            if (!Succeeded(reader)) {
                return false;
            }
            component.SetEnabled(enabled);
            return true;
        }

        /// `elements[0].children[2]` for the element at @p path below the root of a canvas; `root` for the root itself
        String DescribeElementPath(const UIElementPath& path) {
            if (path.empty()) {
                return "root";
            }
            String text;
            for (size_t i = 0; i < path.size(); ++i) {
                text += i == 0 ? "elements" : ".children";
                text += Format("[{}]", path[i]);
            }
            return text;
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
            elements.push_back(found != nullptr && CoreManager::GetDrawWriteLedger().IsNamed(component, *found, expected) ? found : nullptr);
        }

        bool applied = true;
        bool wroteElements = false;
        const EditedField* enabled = nullptr;
        SmallVector<StringView, kInlineHooks> written;
        for (const EditedField& change : _edit.fields) {
            if (!change.element && change.field->name == IComponent::kEnabledFieldName) {
                enabled = &change;
                continue;
            }
            const TypedRef target = TargetOf(component, change, {elements.data(), elements.size()});
            if (!target || !LoadReflectedField(target, *change.field, side == EditSide::Before ? change.before : change.after)) {
                applied = false;
                continue;
            }
            CoreManager::GetDrawWriteLedger().StepWrote(component, change.element ? elements[*change.element] : nullptr, change.part, *change.field);
            if (change.element) {
                wroteElements = true;
                // A theme token that was read has no colour until the element resolves it again
                elements[*change.element]->ResetTheme();
            } else {
                written.push_back(change.field->name);
            }
        }
        if (enabled != nullptr) {
            if (LoadEnabled(component, side == EditSide::Before ? enabled->before : enabled->after)) {
                CoreManager::GetDrawWriteLedger().StepWrote(component, nullptr, {}, *enabled->field);
                written.push_back(IComponent::kEnabledFieldName);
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

    void ComponentEditCommand::Describe(EditDescription& into) const {
        into.node = _address.node;
        into.component = _address.type;
        into.componentPlace = _address.index;
        for (const EditedField& change : _edit.fields) {
            String path;
            if (change.element) {
                path = DescribeElementPath(_edit.elements[*change.element].path);
                path += '.';
                if (!change.part.empty()) {
                    path.append(change.part.data(), change.part.size());
                    path += '.';
                }
            }
            path.append(change.field->name.data(), change.field->name.size());
            into.changes.push_back({eastl::move(path), change.before, change.after});
        }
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

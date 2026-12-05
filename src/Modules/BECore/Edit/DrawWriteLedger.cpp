#include "DrawWriteLedger.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/HashSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kNameField = "name";

        bool IsEditing() {
            return CoreManager::GetPlaySession().IsEditing();
        }

        /// The nodes a save writes: no generated one and nothing below it
        template <typename TVisit>
        void VisitAuthoredNodes(const SceneNode& parent, const TVisit& visit) {
            for (const IntrusivePtr<SceneNode>& child : parent.GetChildren()) {
                if (!child->IsGenerated()) {
                    visit(*child);
                    VisitAuthoredNodes(*child, visit);
                }
            }
        }

        /// The place of the component at @p index among those of its type on its node
        uint32_t OrdinalOf(const SceneNode::ComponentList& components, size_t index) {
            const StringView type = components[index]->GetTypeMeta().typeName;
            return static_cast<uint32_t>(eastl::count_if(components.begin(), components.begin() + static_cast<ptrdiff_t>(index),
                                                         [type](const IntrusivePtr<IComponent>& other) { return other->GetTypeMeta().typeName == type; }));
        }

        IComponent* FindByOrdinal(const SceneNode& node, StringView type, uint32_t ordinal) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName == type && ordinal-- == 0) {
                    return component.Get();
                }
            }
            return nullptr;
        }

    }  // namespace

    Optional<DrawWriteLedger::Target> DrawWriteLedger::Resolve(SceneNode& node, Record& record) {
        IComponent* const component = FindByOrdinal(node, record.componentType, record.componentOrdinal);
        if (component == nullptr) {
            return {};
        }
        TypedRef object = TypedRef::Of(*component);
        if (!record.path.empty()) {
            UICanvasComponent* const canvas = component->Cast<UICanvasComponent>();
            if (canvas == nullptr) {
                return {};
            }
            UIElement& root = canvas->GetRoot();
            UIElement* element = FindElementAt(root, record.path);
            if (element == nullptr || element != record.element.Get()) {
                // The element itself first, wherever a list edit took it; a new object that stands for it is known by its place and name
                UIElementPath moved;
                if (record.element && FindPathOfElement(root, *record.element, moved)) {
                    element = record.element.Get();
                    record.path = eastl::move(moved);
                } else if (element == nullptr || element->name != record.elementName) {
                    return {};
                }
            }
            record.element = IntrusivePtr<UIElement>(element);
            record.elementName = element->name;
            object = TypedRef::Of(*element);
            if (!record.part.empty()) {
                const auto part = eastl::find_if(element->components.begin(), element->components.end(),
                                                 [&record](const IntrusivePtr<UIComponent>& other) { return other && other->GetTypeMeta().typeName == record.part; });
                if (part == element->components.end()) {
                    return {};
                }
                object = TypedRef::Of(**part);
            }
        }
        for (const FieldRef& field : _layouts.Of(*object.type)) {
            if (field.field == record.field) {
                return Target{object, &field};
            }
        }
        return {};
    }

    void DrawWriteLedger::Look(const Target& target, Record& record) {
        const uint64_t hash = HashReflectedField(target.object, *target.field);
        // The text, which allocates, only for a hash not seen at the last look; and a hash may move with what the field does not save
        if (hash != record.seenHash) {
            record.seenHash = hash;
            record.atDrawn = SaveReflectedField(target.object, *target.field) == record.drawn;
        }
        record.superseded = record.superseded || !record.atDrawn;
    }

    void DrawWriteLedger::LookAtNode(SceneNode& node, bool undone) {
        const auto found = _records.find(node.GetRuntimeId());
        if (found == _records.end()) {
            return;
        }
        Vector<Record>& records = found->second;
        for (auto record = records.begin(); record != records.end();) {
            if (record->view != 0) {
                ++record;
                continue;
            }
            const Optional<Target> target = Resolve(node, *record);
            if (!target) {
                record = records.erase(record);
                continue;
            }
            const bool wasAway = !record->atDrawn;
            Look(*target, *record);
            if (undone && wasAway && record->atDrawn) {
                record->superseded = false;
            }
            ++record;
        }
        if (records.empty()) {
            _records.erase(found);
        }
    }

    void DrawWriteLedger::LookAtScene(Scene& scene, bool undone) {
        if (!IsEditing() || _records.empty()) {
            return;
        }
        VisitAuthoredNodes(scene.GetRootNode(), [this, undone](SceneNode& node) { LookAtNode(node, undone); });
    }

    void DrawWriteLedger::Observe(Scene& scene) {
        LookAtScene(scene, false);
    }

    void DrawWriteLedger::StepsApplied(Scene& scene) {
        LookAtScene(scene, true);
    }

    void DrawWriteLedger::BeginDraw(Scene& scene) {
        // A draw inside a draw is part of the outer one
        if (_drawn != nullptr || _openViews != 0 || !IsEditing()) {
            return;
        }
        BE_PROFILE_SCOPE("DrawWriteLedger::BeginDraw");
        _drawn = &scene;
        _slotCount = 0;
        VisitAuthoredNodes(scene.GetRootNode(), [this](SceneNode& node) {
            LookAtNode(node, false);
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (_slotCount == _slots.size()) {
                    _slots.push_back(MakeUnique<Slot>());
                }
                Slot& slot = *_slots[_slotCount++];
                slot.component = component;
                slot.state.Capture(*component);
            }
        });
    }

    void DrawWriteLedger::EndDraw(Scene& scene) {
        if (_drawn != &scene) {
            return;
        }
        BE_PROFILE_SCOPE("DrawWriteLedger::EndDraw");
        for (size_t i = 0; i < _slotCount; ++i) {
            Slot& slot = *_slots[i];
            const ComponentEdit edit = slot.state.Diff(*slot.component);
            if (!edit.fields.empty()) {
                RecordDrawn(*slot.component, edit);
            }
            // Nothing of the scene is held between two draws: a removed component must die when it is removed
            slot.component.Reset();
            slot.state.Release();
        }
        _drawn = nullptr;
    }

    void DrawWriteLedger::RecordDrawn(IComponent& component, const ComponentEdit& edit) {
        SceneNode& node = component.GetNode();
        const auto& components = node.GetComponents();
        const auto at = eastl::find_if(components.begin(), components.end(), [&component](const IntrusivePtr<IComponent>& other) { return other.Get() == &component; });
        ASSERT(at != components.end());
        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t ordinal = OrdinalOf(components, static_cast<size_t>(at - components.begin()));
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        Vector<Record>& records = _records[node.GetRuntimeId()];

        for (const EditedField& change : edit.fields) {
            if (change.before == change.after) {
                continue;
            }
            const EditedElement* const edited = change.element ? &edit.elements[*change.element] : nullptr;
            UIElement* const element = edited != nullptr ? FindElementAt(canvas->GetRoot(), edited->path) : nullptr;
            auto record = eastl::find_if(records.begin(), records.end(), [&](const Record& known) {
                return known.field == change.field && known.part == change.part && known.element.Get() == element && known.componentOrdinal == ordinal && known.componentType == type;
            });
            // Over the drawn value the authored one stays; over any other value, which somebody else set, that one is what was authored
            const bool overDrawn = record != records.end() && !record->superseded && record->drawn == change.before;
            if (record == records.end()) {
                record = &records.emplace_back();
                record->componentType = type;
                record->componentOrdinal = ordinal;
                record->element = IntrusivePtr<UIElement>(element);
                record->part = change.part;
                record->field = change.field;
            }
            if (!overDrawn) {
                record->authored = change.before;
                record->authoredName = edited != nullptr ? edited->nameBefore : PoolString{};
                record->superseded = false;
            }
            record->drawn = change.after;
            if (record->drawn == record->authored) {
                records.erase(record);
                continue;
            }
            if (edited != nullptr) {
                record->path = edited->path;
                record->elementName = edited->nameAfter;
            }
            record->seenHash = 0;
            record->atDrawn = false;
            if (const Optional<Target> target = Resolve(node, *record)) {
                // The value is the drawn one, by definition
                record->seenHash = HashReflectedField(target->object, *target->field);
                record->atDrawn = true;
            }
        }
        if (records.empty()) {
            _records.erase(node.GetRuntimeId());
        }
    }

    const String* DrawWriteLedger::FindAuthoredText(IComponent& component, const UIElement* element, const UIComponent* part, const FieldDesc& field) {
        SceneNode* const node = component.TryGetNode();
        if (node == nullptr || !IsEditing()) {
            return nullptr;
        }
        LookAtNode(*node, false);
        const auto found = _records.find(node->GetRuntimeId());
        if (found == _records.end()) {
            return nullptr;
        }
        const StringView partType = part != nullptr ? part->GetTypeMeta().typeName : StringView{};
        for (const Record& record : found->second) {
            if (record.field == &field && record.element.Get() == element && record.part == partType && FindByOrdinal(*node, record.componentType, record.componentOrdinal) == &component) {
                // In a view the object holds the authored value already
                return record.view != 0 || record.Applies() ? &record.authored : nullptr;
            }
        }
        return nullptr;
    }

    PoolString DrawWriteLedger::FindAuthoredName(IComponent& component, const UIElement& element) {
        SceneNode* const node = component.TryGetNode();
        if (node == nullptr || !IsEditing()) {
            return element.name;
        }
        LookAtNode(*node, false);
        if (const auto found = _records.find(node->GetRuntimeId()); found != _records.end()) {
            for (const Record& record : found->second) {
                if (record.element.Get() == &element && record.part.empty() && record.field->name == kNameField && (record.view != 0 || record.Applies())) {
                    return record.authoredName;
                }
            }
        }
        return element.name;
    }

    uint64_t DrawWriteLedger::HashApplying(SceneNode& node) {
        if (!IsEditing()) {
            return 0;
        }
        LookAtNode(node, false);
        const auto found = _records.find(node.GetRuntimeId());
        if (found == _records.end()) {
            return 0;
        }
        HashSerializer hash;
        for (const Record& record : found->second) {
            if (record.view == 0 && !record.Applies()) {
                continue;
            }
            hash.WriteAttribute("component", record.componentType);
            hash.WriteAttribute("ordinal", record.componentOrdinal);
            hash.WriteAttribute("element", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(record.element.Get())));
            hash.WriteAttribute("part", record.part);
            hash.WriteAttribute("field", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(record.field)));
            hash.WriteAttribute("authored", StringView(record.authored.data(), record.authored.size()));
        }
        return hash.Hash();
    }

    void DrawWriteLedger::Release(IComponent& component) {
        SceneNode* const node = component.TryGetNode();
        if (node == nullptr || _openViews != 0 || !IsEditing()) {
            return;
        }
        LookAtNode(*node, false);
        const auto found = _records.find(node->GetRuntimeId());
        if (found == _records.end()) {
            return;
        }
        const size_t index = ComponentIndexOf(*node, component);
        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t ordinal = OrdinalOf(node->GetComponents(), index);
        ComponentEdit edit;
        Vector<Record>& records = found->second;
        for (auto record = records.begin(); record != records.end();) {
            if (!record->Applies() || record->componentOrdinal != ordinal || record->componentType != type) {
                ++record;
                continue;
            }
            AddToEdit(*record, edit);
            record = records.erase(record);
        }
        if (records.empty()) {
            _records.erase(found);
        }
        // After the records are gone: a hook of the component may look into the ledger
        if (!edit.fields.empty()) {
            // A refused text is logged by Apply, and the field keeps the drawn value
            static_cast<void>(ComponentEditCommand(ComponentAddress{node->GetRuntimeId(), index, type}, eastl::move(edit)).Apply(component, EditSide::Before));
        }
    }

    void DrawWriteLedger::Forget(Span<const uint64_t> nodes) {
        for (const uint64_t node : nodes) {
            _records.erase(node);
        }
    }

    void DrawWriteLedger::ReleaseObjects() {
        for (auto& [node, records] : _records) {
            for (Record& record : records) {
                record.element.Reset();
            }
        }
    }

    void DrawWriteLedger::Clear() {
        _records.clear();
        _slots.clear();
        _slotCount = 0;
        _drawn = nullptr;
    }

    void DrawWriteLedger::AddToEdit(const Record& record, ComponentEdit& edit) {
        EditedField change{{}, record.part, record.field, record.authored, record.drawn};
        if (!record.path.empty()) {
            auto element = eastl::find_if(edit.elements.begin(), edit.elements.end(), [&record](const EditedElement& known) { return known.path == record.path; });
            if (element == edit.elements.end()) {
                element = &edit.elements.emplace_back(EditedElement{record.path, record.elementName, record.elementName, {}, {}});
            }
            if (record.part.empty() && record.field->name == kNameField) {
                element->nameBefore = record.authoredName;
            }
            change.element = static_cast<size_t>(element - edit.elements.begin());
        }
        edit.fields.push_back(eastl::move(change));
    }

    uint32_t DrawWriteLedger::OpenView(Scene& scene, Vector<Written>& written) {
        if (!IsEditing()) {
            return 0;
        }
        Observe(scene);
        ++_openViews;
        const uint32_t view = ++_lastView;
        VisitAuthoredNodes(scene.GetRootNode(), [&](SceneNode& node) {
            const auto found = _records.find(node.GetRuntimeId());
            if (found == _records.end()) {
                return;
            }
            const auto& components = node.GetComponents();
            for (size_t index = 0; index < components.size(); ++index) {
                IComponent& component = *components[index];
                const StringView type = component.GetTypeMeta().typeName;
                const uint32_t ordinal = OrdinalOf(components, index);
                ComponentEdit edit;
                for (Record& record : found->second) {
                    if (record.view != 0 || !record.Applies() || record.componentOrdinal != ordinal || record.componentType != type) {
                        continue;
                    }
                    AddToEdit(record, edit);
                    record.view = view;
                }
                if (!edit.fields.empty()) {
                    written.push_back({components[index], MakeUnique<ComponentEditCommand>(ComponentAddress{node.GetRuntimeId(), index, type}, eastl::move(edit))});
                }
            }
        });
        // After the walk: a hook of a component that is written may look into the ledger
        for (const Written& one : written) {
            // A refused text is logged by Apply, and the field keeps the drawn value
            static_cast<void>(one.command->Apply(*one.component, EditSide::Before));
        }
        return view;
    }

    void DrawWriteLedger::CloseView(uint32_t view, const Vector<Written>& written) {
        for (auto one = written.rbegin(); one != written.rend(); ++one) {
            static_cast<void>(one->command->Apply(*one->component, EditSide::After));
        }
        for (auto& [node, records] : _records) {
            for (Record& record : records) {
                if (record.view == view) {
                    record.view = 0;
                }
            }
        }
        --_openViews;
    }

    AuthoredView::AuthoredView(Scene& scene) : _view(CoreManager::GetDrawWriteLedger().OpenView(scene, _written)) {}

    AuthoredView::~AuthoredView() {
        if (_view != 0) {
            CoreManager::GetDrawWriteLedger().CloseView(_view, _written);
        }
    }

}  // namespace BECore

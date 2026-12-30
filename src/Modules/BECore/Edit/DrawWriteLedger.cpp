#include "DrawWriteLedger.h"

#include <BECore/Edit/EditInternal.h>
#include <BECore/Edit/FieldTextMerge.h>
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

        constexpr StringView kStyleField = "style";

        /// @p text in the form the `save` of @p field writes it: a merge of two texts may hold the attributes in another order. @p text where no object of
        /// @p type can be made or it refuses the text
        String AsSaved(const TypeInfo& type, const FieldRef& field, String text) {
            if (type.create == nullptr) {
                return text;
            }
            const OwnedObject made = type.create();
            const TypedRef object{made.Get(), &type, false};
            return LoadReflectedField(object, *field.field, text) ? SaveReflectedField(object, field) : text;
        }

        /// `style.rect` of an element whose `style` saves as @p text
        UIRectSpec RectOfStyle(const FieldDesc& style, const String& text) {
            const IntrusivePtr<UIElement> element = New<UIElement>();
            static_cast<void>(LoadReflectedField(TypedRef::Of(*element), style, text));
            return element->style.rect;
        }

    }  // namespace

    Optional<DrawWriteLedger::Target> DrawWriteLedger::TargetAt(IComponent& component, UIElement* element, StringView part, const FieldDesc& field) {
        TypedRef object = element != nullptr ? TypedRef::Of(*element) : TypedRef::Of(component);
        if (element != nullptr && !part.empty()) {
            const auto found =
                eastl::find_if(element->components.begin(), element->components.end(), [part](const IntrusivePtr<UIComponent>& other) { return other && other->GetTypeMeta().typeName == part; });
            if (found == element->components.end()) {
                return {};
            }
            object = TypedRef::Of(**found);
        }
        for (const FieldRef& ref : _layouts.Of(*object.type)) {
            if (ref.field == &field) {
                return Target{object, &ref};
            }
        }
        return {};
    }

    Vector<DrawWriteLedger::Record>::iterator DrawWriteLedger::FindRecord(Vector<Record>& records, StringView componentType, uint32_t componentOrdinal, const UIElement* element, StringView part,
                                                                          const FieldDesc* field) {
        return eastl::find_if(records.begin(), records.end(), [&](const Record& known) {
            return known.field == field && known.part == part && known.element.Get() == element && known.componentOrdinal == componentOrdinal && known.componentType == componentType;
        });
    }

    void DrawWriteLedger::MarkDrawn(const Target& target, Record& record) {
        record.seenHash = HashReflectedField(target.object, *target.field);
        record.atDrawn = true;
    }

    Optional<DrawWriteLedger::Target> DrawWriteLedger::Resolve(SceneNode& node, Record& record) {
        IComponent* const component = FindComponentByOrdinal(node, record.componentType, record.componentOrdinal);
        if (component == nullptr) {
            return {};
        }
        UIElement* element = nullptr;
        if (!record.path.empty()) {
            UICanvasComponent* const canvas = component->Cast<UICanvasComponent>();
            if (canvas == nullptr) {
                return {};
            }
            UIElement& root = canvas->GetRoot();
            element = FindElementAt(root, record.path);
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
        }
        return TargetAt(*component, element, record.part, *record.field);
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
        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t ordinal = ComponentOrdinalOf(node, component);
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        Vector<Record>& records = _records[node.GetRuntimeId()];

        for (const EditedField& change : edit.fields) {
            if (change.before == change.after) {
                continue;
            }
            const EditedElement* const edited = change.element ? &edit.elements[*change.element] : nullptr;
            UIElement* const element = edited != nullptr ? FindElementAt(canvas->GetRoot(), edited->path) : nullptr;
            auto record = FindRecord(records, type, ordinal, element, change.part, change.field);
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
                MarkDrawn(*target, *record);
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
            if (record.field == &field && record.element.Get() == element && record.part == partType && FindComponentByOrdinal(*node, record.componentType, record.componentOrdinal) == &component) {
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

    bool DrawWriteLedger::IsNamed(IComponent& component, const UIElement& element, PoolString name) {
        return element.name == name || FindAuthoredName(component, element) == name;
    }

    void DrawWriteLedger::NoteApplying(IComponent& component, DrawnNotes& notes) {
        SceneNode* const node = component.TryGetNode();
        Vector<Record>* records = nullptr;
        if (node != nullptr && IsEditing()) {
            LookAtNode(*node, false);
            if (const auto found = _records.find(node->GetRuntimeId()); found != _records.end()) {
                records = &found->second;
            }
        }
        if (records == nullptr) {
            notes.fields.clear();
            notes.hash = 0;
            return;
        }
        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t ordinal = ComponentOrdinalOf(*node, component);
        const auto isNoted = [type, ordinal](const Record& record) { return record.view == 0 && record.Applies() && record.componentOrdinal == ordinal && record.componentType == type; };
        HashSerializer hash;
        hash.WriteAttribute("component", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&component)));
        size_t count = 0;
        for (const Record& record : *records) {
            if (!isNoted(record)) {
                continue;
            }
            ++count;
            hash.WriteAttribute("element", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(record.element.Get())));
            for (const uint32_t index : record.path) {
                hash.WriteAttribute("index", index);
            }
            hash.WriteAttribute("part", record.part);
            hash.WriteAttribute("field", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(record.field)));
            hash.WriteAttribute("authored", StringView(record.authored.data(), record.authored.size()));
            hash.WriteAttribute("drawn", StringView(record.drawn.data(), record.drawn.size()));
            hash.WriteAttribute("authoredName", record.authoredName.ToStringView());
        }
        if (count != 0 && hash.Hash() == notes.hash) {
            return;
        }
        notes.fields.clear();
        notes.hash = count != 0 ? hash.Hash() : 0;
        for (const Record& record : *records) {
            if (isNoted(record)) {
                notes.fields.push_back({record.element, record.path, record.part, record.field, record.authored, record.drawn, record.authoredName});
            }
        }
    }

    void DrawWriteLedger::AddUnchanged(IComponent& component, const DrawnNotes& notes, ComponentEdit& edit) {
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        for (const DrawnField& note : notes.fields) {
            UIElement* const element = note.element.Get();
            if (element != nullptr && (canvas == nullptr || FindElementAt(canvas->GetRoot(), note.path) != element)) {
                continue;
            }
            const bool named = eastl::any_of(edit.fields.begin(), edit.fields.end(), [&](const EditedField& field) {
                const bool sameElement = field.element ? element != nullptr && edit.elements[*field.element].path == note.path : element == nullptr;
                return sameElement && field.part == note.part && field.field == note.field;
            });
            const Optional<Target> target = named ? Optional<Target>() : TargetAt(component, element, note.part, *note.field);
            if (!target || SaveReflectedField(target->object, *target->field) != note.drawn) {
                continue;
            }
            EditedField change{{}, note.part, note.field, note.drawn, note.drawn};
            if (element != nullptr) {
                auto edited = eastl::find_if(edit.elements.begin(), edit.elements.end(), [&note](const EditedElement& known) { return known.path == note.path; });
                if (edited == edit.elements.end()) {
                    edited = &edit.elements.emplace_back(EditedElement{note.path, element->name, element->name, element->style.rect, element->style.rect});
                }
                change.element = static_cast<size_t>(edited - edit.elements.begin());
            }
            edit.fields.push_back(eastl::move(change));
        }
    }

    void DrawWriteLedger::MakeAuthored(IComponent& component, const DrawnNotes& notes, ComponentEdit& edit) {
        SceneNode* const node = component.TryGetNode();
        if (node == nullptr || !IsEditing()) {
            return;
        }
        LookAtNode(*node, false);
        const uint64_t id = node->GetRuntimeId();
        if (notes.fields.empty() && _records.find(id) == _records.end()) {
            return;
        }
        AddUnchanged(component, notes, edit);

        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t ordinal = ComponentOrdinalOf(*node, component);
        UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
        Vector<Record>& records = _records[id];
        for (EditedField& change : edit.fields) {
            EditedElement* const edited = change.element ? &edit.elements[*change.element] : nullptr;
            UIElement* const element = edited != nullptr ? FindElementAt(canvas->GetRoot(), edited->path) : nullptr;
            const auto note = eastl::find_if(notes.fields.begin(), notes.fields.end(),
                                             [&](const DrawnField& known) { return known.field == change.field && known.part == change.part && known.element.Get() == element; });
            const bool noted = note != notes.fields.end();
            auto record = FindRecord(records, type, ordinal, element, change.part, change.field);
            const bool recorded = record != records.end();
            // In a view the object holds the authored value already
            if ((!noted && !recorded) || (recorded && record->view != 0)) {
                continue;
            }
            const Optional<Target> target = TargetAt(component, element, change.part, *change.field);
            if (!target) {
                continue;
            }
            const String base = change.before;
            const String live = change.after;
            const String baseAuthored = noted ? note->authored : base;
            const bool applies = recorded && record->Applies();
            const String now = applies ? record->authored : live;
            // Of what the edit changed in a drawn value, only that goes over the authored one
            String after = now;
            if (baseAuthored != base) {
                after = now == base ? baseAuthored : AsSaved(*target->object.type, *target->field, MergeFieldText(base, now, baseAuthored));
            }

            const bool isName = element != nullptr && change.part.empty() && change.field->name == kNameField;
            PoolString authoredName;
            if (isName) {
                const PoolString nameBefore = noted ? note->authoredName : edited->nameBefore;
                const PoolString nameNow = applies ? record->authoredName : element->name;
                authoredName = after == baseAuthored && after != now ? nameBefore : nameNow;
                // A step holds authored names (IsNamed); where the name is not written both sides are the one it has
                edited->nameBefore = baseAuthored != after ? nameBefore : authoredName;
                edited->nameAfter = authoredName;
            }
            if (element != nullptr && change.part.empty() && change.field->name == kStyleField) {
                edited->rectBefore = RectOfStyle(*change.field, baseAuthored);
                edited->rectAfter = RectOfStyle(*change.field, after);
            }
            change.before = baseAuthored;
            change.after = after;

            if (live == after) {
                if (recorded) {
                    records.erase(record);
                }
                continue;
            }
            if (!recorded) {
                record = &records.emplace_back();
                record->componentType = type;
                record->componentOrdinal = ordinal;
                record->element = IntrusivePtr<UIElement>(element);
                record->part = change.part;
                record->field = change.field;
            }
            if (edited != nullptr) {
                record->path = edited->path;
                record->elementName = element->name;
            }
            record->authored = eastl::move(after);
            record->authoredName = authoredName;
            record->drawn = live;
            record->superseded = false;
            MarkDrawn(*target, *record);
        }
        if (records.empty()) {
            _records.erase(id);
        }

        edit.fields.erase(eastl::remove_if(edit.fields.begin(), edit.fields.end(), [](const EditedField& field) { return field.before == field.after; }), edit.fields.end());
        // And the elements that no field names any more
        Vector<EditedElement> elements;
        SmallVector<Optional<size_t>, 4> moved;
        moved.resize(edit.elements.size());
        for (EditedField& field : edit.fields) {
            if (!field.element) {
                continue;
            }
            Optional<size_t>& to = moved[*field.element];
            if (!to) {
                to = elements.size();
                elements.push_back(eastl::move(edit.elements[*field.element]));
            }
            field.element = *to;
        }
        edit.elements = eastl::move(elements);
    }

    void DrawWriteLedger::ReviveDrawn(IComponent& component, const DrawnNotes& notes) {
        SceneNode* const node = component.TryGetNode();
        if (node == nullptr || !IsEditing() || notes.fields.empty()) {
            return;
        }
        LookAtNode(*node, false);
        const StringView type = component.GetTypeMeta().typeName;
        const uint32_t ordinal = ComponentOrdinalOf(*node, component);
        for (const DrawnField& note : notes.fields) {
            Record revived{type, ordinal, note.element, note.path, note.element ? note.element->name : PoolString{}, note.authoredName, note.part, note.field, note.authored, note.drawn};
            const Optional<Target> target = Resolve(*node, revived);
            if (!target || SaveReflectedField(target->object, *target->field) != note.drawn) {
                continue;
            }
            MarkDrawn(*target, revived);
            Vector<Record>& records = _records[node->GetRuntimeId()];
            const auto record = FindRecord(records, type, ordinal, revived.element.Get(), note.part, note.field);
            if (record == records.end()) {
                records.push_back(eastl::move(revived));
            } else {
                *record = eastl::move(revived);
            }
        }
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
        const uint32_t ordinal = ComponentOrdinalOf(*node, component);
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
                const uint32_t ordinal = ComponentOrdinalOf(node, component);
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

// The way back of the items of InstanceOverrides.

#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/SceneEditCommands.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kNameField = "name";
        constexpr StringView kElementsField = "elements";
        constexpr StringView kPartsField = "components";

        /// The most changes of a list that one RevertAll() follows: a bound against a component that makes back what is taken from it
        constexpr size_t kMaxRevertRounds = 4096;

        /// What a revert writes into a node as it was read: the fields a component does not save too, and the instances as instances
        constexpr NodeWriteOptions kAsRead{.keepUnsavedFields = true, .keepSourceRefs = true};

        IComponent* FindComponentOf(const SceneNode& node, StringView type, uint32_t ordinal) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName == type && ordinal-- == 0) {
                    return component.Get();
                }
            }
            return nullptr;
        }

        /// The element at @p indices below `elements` of @p canvas; null when there is none
        UIElement* FindAuthoredElement(const UICanvasComponent& canvas, const UIElementPath& indices) {
            const Vector<IntrusivePtr<UIElement>>* list = &canvas._elements;
            UIElement* element = nullptr;
            for (const uint32_t index : indices) {
                if (index >= list->size() || !(*list)[index]) {
                    return nullptr;
                }
                element = (*list)[index].Get();
                list = &element->children;
            }
            return element;
        }

        /// The property path of the list @p list of the element at @p owner below `elements`; with no owner `elements` itself
        String ListPath(const UIElementPath& owner, StringView list) {
            String path(kElementsField.data(), kElementsField.size());
            for (size_t i = 0; i < owner.size(); ++i) {
                path += "[{}].{}"_format(owner[i], i + 1 < owner.size() ? kChildrenElementName : list);
            }
            return path;
        }

        /// Puts into @p out what the list field @p list of @p owner saves, and answers its item at @p at
        pugi::xml_node SaveListItem(const TypedRef& owner, StringView list, size_t at, pugi::xml_document& out) {
            for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(*owner.type)) {
                if (field.field->name != list) {
                    continue;
                }
                const String text = SaveReflectedField(owner, field);
                if (!out.load_buffer(text.data(), text.size())) {
                    break;
                }
                pugi::xml_node item = out.document_element().first_child().first_child();
                while (item && at-- > 0) {
                    item = item.next_sibling();
                }
                return item;
            }
            return {};
        }

        /// Writes @p text, the saved form of @p field, into the component or, with @p element, into that element of its canvas or the UI component @p part of it
        bool RevertField(Scene& scene, IComponent& component, UIElement* element, StringView part, const FieldDesc& field, const String& text, StringView label) {
            ComponentEdit edit;
            Optional<size_t> edited;
            if (element != nullptr) {
                UICanvasComponent* const canvas = component.Cast<UICanvasComponent>();
                UIElementPath path;
                if (canvas == nullptr || !FindPathOfElement(canvas->GetRoot(), *element, path)) {
                    return false;
                }
                edit.elements.push_back({eastl::move(path), element->name, element->name, {}, {}});
                edited = 0;
            }
            edit.fields.push_back({edited, part, &field, {}, text});

            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneEditCapture capture;
            IComponent* const components[] = {&component};
            history.BeginEdit(scene, capture, components);
            const bool applied = ComponentEditCommand(AddressOf(component), eastl::move(edit)).Apply(component, EditSide::After);
            return history.CommitEdit(scene, capture, label) && applied;
        }

        bool InsertComponentOf(Scene& scene, SceneNode& node, const IComponent& prefab, size_t at, StringView what) {
            pugi::xml_document written;
            AppendComponentElement(written, prefab, kAsRead);
            IntrusivePtr<IComponent> made = DeserializeComponent(written.first_child(), what);
            return made && CoreManager::GetSceneEditHistory().InsertComponent(scene, node, eastl::move(made), at);
        }

        bool InsertNodeOf(Scene& scene, SceneNode& parent, const SceneNode& prefab, size_t at, StringView what) {
            pugi::xml_document written;
            AppendNodeElement(written, prefab, kAsRead);
            const IntrusivePtr<SceneNode> made = DeserializeNode(written.first_child(), what);
            return scene.InsertNode(made, &parent, at) && CoreManager::GetSceneEditHistory().RecordAddedNode(scene, *made);
        }

        /// Puts back into the list @p list at @p listOwner of the canvas @p component the item that the list of @p prefabOwner saves at @p prefabAt
        bool InsertListItemOf(Scene& scene, IComponent& component, const UIElementPath& listOwner, StringView list, size_t at, const TypedRef& prefabOwner, size_t prefabAt, StringView what) {
            // Without an element above it the list is that of the canvas, which has another name than those of elements
            const StringView prefabList = listOwner.empty() ? kElementsField : list;
            pugi::xml_document saved;
            const pugi::xml_node item = SaveListItem(prefabOwner, prefabList, prefabAt, saved);
            XmlDeserializer reader;
            if (!item || !reader.LoadFromXmlNode(XmlNode{item})) {
                return false;
            }
            const bool inserted = CoreManager::GetSceneEditHistory().InsertLoadedListElement(scene, component, ListPath(listOwner, list), at, reader).has_value();
            if (reader.HasErrors()) {
                LogDeserializeErrors(what, reader);
            }
            return inserted;
        }

        /// What @p item was is the prefab's again, so the journal must not call it an edit: an undo of the revert brings back what was there, edited or written by code,
        /// and "Apply" must not take it for the person's. Answers @p reverted
        bool Reverted(SceneEditHistory& history, const InstanceOverride& item, bool reverted) {
            if (reverted) {
                history.ForgetEdit(item.MakeEditKey());
                if (item.kind == InstanceOverrideKind::WholeComponent) {
                    history.ForgetEdit(EditKey::OfElementList(item.node, item.componentType, item.componentOrdinal));
                }
            }
            return reverted;
        }

    }  // namespace

    bool InstanceOverrides::Apply(Scene& scene, const InstanceOverride& item) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), item.node);
        if (node == nullptr) {
            return false;
        }
        const SceneEditHistory::JournalPause pause(history);
        switch (item.kind) {
            case InstanceOverrideKind::NodeField:
                return Reverted(history, item,
                                item.field->name == kNameField ? history.RenameNode(scene, *node, item._prefabNode->GetName()) : history.SetNodeLayer(scene, *node, item._prefabNode->GetLayer()));
            case InstanceOverrideKind::ChildAdded: {
                SceneNode* const child = FindNodeByRuntimeId(*node, item.child);
                return Reverted(history, item, child != nullptr && history.RemoveNode(scene, *child));
            }
            case InstanceOverrideKind::ChildRemoved:
                return Reverted(history, item, InsertNodeOf(scene, *node, *item._prefabNode, item._at, item.label));
            case InstanceOverrideKind::ComponentRemoved:
                return Reverted(history, item, InsertComponentOf(scene, *node, *item._prefabComponent, item._at, item.label));
            default:
                break;
        }

        IComponent* const component = FindComponentOf(*node, item.componentType, item.componentOrdinal);
        if (component == nullptr) {
            return false;
        }
        // What a draw wrote over authored values gives way to them first, so that an undo of the step brings back what was authored
        CoreManager::GetDrawWriteLedger().Release(*component);
        UICanvasComponent* const canvas = component->Cast<UICanvasComponent>();
        switch (item.kind) {
            case InstanceOverrideKind::ComponentField:
                return Reverted(history, item, RevertField(scene, *component, nullptr, {}, *item.field, item.prefab, item.label));
            case InstanceOverrideKind::ElementField: {
                UIElement* const element = canvas != nullptr ? FindAuthoredElement(*canvas, item._indices) : nullptr;
                return Reverted(history, item, element != nullptr && RevertField(scene, *component, element, item.part, *item.field, item.prefab, item.label));
            }
            case InstanceOverrideKind::ElementAdded:
                return Reverted(history, item, history.RemoveListElement(scene, *component, ListPath(item._indices, kChildrenElementName), item._at).has_value());
            case InstanceOverrideKind::PartAdded:
                return Reverted(history, item, history.RemoveListElement(scene, *component, ListPath(item._indices, kPartsField), item._at).has_value());
            case InstanceOverrideKind::ElementRemoved:
                return Reverted(history, item, InsertListItemOf(scene, *component, item._indices, kChildrenElementName, item._at, item._prefabOwner, item._prefabAt, item.label));
            case InstanceOverrideKind::PartRemoved:
                return Reverted(history, item, InsertListItemOf(scene, *component, item._indices, kPartsField, item._at, item._prefabOwner, item._prefabAt, item.label));
            case InstanceOverrideKind::ComponentAdded:
                // The removal renumbers the keys of those behind it into the place of this one's: its own goes ahead of that
                history.ForgetEdit(item.MakeEditKey());
                return history.RemoveComponent(scene, *node, *component);
            case InstanceOverrideKind::WholeComponent:
                return Reverted(history, item, history.RemoveComponent(scene, *node, item.componentType) && InsertComponentOf(scene, *node, *item._prefabComponent, item._at, item.label));
            default:
                return false;
        }
    }

    bool InstanceOverrides::Revert(Scene& scene, const InstanceOverride& item) {
        const InstanceOverride wanted = item;  // it may be one of the list, which is made again
        SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), wanted.node);
        if (node == nullptr) {
            return false;
        }
        const Span<const InstanceOverride> items = Of(*node);
        const auto found = eastl::find_if(items.begin(), items.end(), [&wanted](const InstanceOverride& other) { return other.SameTarget(wanted); });
        if (found == items.end() || !found->IsRevertible()) {
            return false;
        }
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.BeginGroup(scene, "Revert {}"_format(wanted.label));
        const bool applied = Apply(scene, *found);
        return history.EndGroup() && applied;
    }

    bool InstanceOverrides::RevertAll(Scene& scene, SceneNode& node) {
        const uint64_t asked = node.GetRuntimeId();
        const auto isWanted = [asked](const InstanceOverride& item) {
            const bool ownName = item.kind == InstanceOverrideKind::NodeField && item.node == asked && item.field->name == kNameField;
            return item.IsRevertible() && !ownName;
        };
        const Span<const InstanceOverride> first = Of(node);
        // Nothing to do leaves the history bound as it is
        if (!eastl::any_of(first.begin(), first.end(), isWanted)) {
            return false;
        }
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.BeginGroup(scene, "Revert all of {}"_format(node.GetName().CStr()));
        bool listChanged = true;
        for (size_t round = 0; listChanged && round < kMaxRevertRounds; ++round) {
            listChanged = false;
            SceneNode* const current = FindNodeByRuntimeId(scene.GetRootNode(), asked);
            if (current == nullptr) {
                break;  // it was an addition itself
            }
            // A change of a list moves what the other items say, so they are asked again after one
            for (const InstanceOverride& item : Of(*current)) {
                if (isWanted(item) && Apply(scene, item) && !IsFieldKind(item.kind)) {
                    listChanged = true;
                    break;
                }
            }
        }
        return history.EndGroup();
    }

}  // namespace BECore

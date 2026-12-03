#include "ComponentDefaults.h"

#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/HashSerializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    namespace {

        /// The longest default text, in bytes: it is one line of a tooltip
        constexpr size_t kMaxDefaultTextBytes = 96;
        constexpr size_t kInlineResets = 16;

        String JoinAttributes(pugi::xml_node element) {
            String text;
            for (const pugi::xml_attribute attribute : element.attributes()) {
                if (!text.empty()) {
                    text += ", ";
                }
                text += "{}={}"_format(attribute.name(), attribute.value());
            }
            return text;
        }

        /// What the default's save of one field wrote under @p root, as one line
        String DescribeSaved(const TypeDesc& type, StringView name, pugi::xml_node root) {
            for (const pugi::xml_attribute attribute : root.attributes()) {
                if (name == attribute.name()) {
                    return *attribute.value() != '\0' ? String(attribute.value()) : String("empty");
                }
            }
            for (const pugi::xml_node child : root.children()) {
                if (name != child.name()) {
                    continue;
                }
                const TypeDesc& shown = type.kind == TypeKind::Optional && type.element != nullptr ? *type.element : type;
                if (shown.kind == TypeKind::List || shown.kind == TypeKind::Map) {
                    size_t items = 0;
                    for (pugi::xml_node item = child.first_child(); item; item = item.next_sibling()) {
                        ++items;
                    }
                    return items == 0 ? String("empty") : "{} items"_format(items);
                }
                String text = JoinAttributes(child);
                if (child.first_child()) {
                    text += text.empty() ? "..." : ", ...";
                }
                return text.empty() ? String("empty") : text;
            }
            return "none";
        }

        /// Cuts @p text to the longest default text, never inside a UTF-8 sequence
        void CutToOneTooltipLine(String& text) {
            if (text.size() <= kMaxDefaultTextBytes) {
                return;
            }
            constexpr uint8_t kContinuationMask = 0xC0;
            constexpr uint8_t kContinuationBits = 0x80;
            size_t size = kMaxDefaultTextBytes;
            while (size > 0 && (static_cast<uint8_t>(text[size]) & kContinuationMask) == kContinuationBits) {
                --size;
            }
            text.resize(size);
            text += "...";
        }

    }  // namespace

    struct ComponentDefaults::Field {
        const FieldDesc* desc = nullptr;
        /// From the address of the component's own type to the subobject that declares the field: what `save` and `load` take
        size_t ownerOffset = 0;
        uint64_t defaultHash = 0;
        String defaultText;

        [[nodiscard]] void* OwnerIn(const TypedRef& object) const {
            return static_cast<char*>(object.object) + ownerOffset;
        }

        [[nodiscard]] uint64_t HashIn(const TypedRef& object) const {
            HashSerializer hash;
            desc->save(OwnerIn(object), hash);
            return hash.Hash();
        }

        [[nodiscard]] bool Resettable() const {
            return desc->load != nullptr && !desc->attributes.readOnly;
        }
    };

    struct ComponentDefaults::Prototype {
        /// Empty for a type the factory cannot make, which has no field here
        IntrusivePtr<IComponent> component;
        Vector<Field> fields;

        [[nodiscard]] const Field* Find(StringView name) const {
            for (const Field& field : fields) {
                if (field.desc->name == name) {
                    return &field;
                }
            }
            return nullptr;
        }

        /// Writes the default of @p field into @p target through the XML of the one and the load of the other
        [[nodiscard]] bool Restore(const Field& field, const TypedRef& target) const {
            XmlSerializer saved;
            field.desc->save(field.OwnerIn(TypedRef::Of(*component)), saved);
            XmlDeserializer reader;
            if (!reader.LoadFromXmlNode(XmlNode{saved.GetRootNode()})) {
                return false;
            }
            field.desc->load(field.OwnerIn(target), reader);
            if (reader.HasErrors()) {
                LogDeserializeErrors("ComponentDefaults", reader);
                return false;
            }
            return true;
        }
    };

    ComponentDefaults::ComponentDefaults() = default;
    ComponentDefaults::~ComponentDefaults() = default;

    const ComponentDefaults::Prototype& ComponentDefaults::PrototypeOf(const ClassMeta& meta) {
        if (const auto found = _prototypes.find(meta.typeHash); found != _prototypes.end()) {
            return *found->second;
        }
        UniquePtr<Prototype> prototype = MakeUnique<Prototype>();
        prototype->component = AbstractFactory<IComponent>::GetInstance().Create(meta);
        if (prototype->component) {
            if (const TypedRef defaults = TypedRef::Of(*prototype->component)) {
                const TypeRegistry& registry = TypeRegistry::GetInstance();
                for (const FieldRef& ref : registry.AllFields(*defaults.type)) {
                    const FieldDesc& desc = *ref.field;
                    if (desc.attributes.hidden || desc.save == nullptr || HoldsObjectPointer(*desc.type)) {
                        continue;
                    }
                    Field field{&desc, ref.offset - desc.offset};
                    field.defaultHash = field.HashIn(defaults);
                    XmlSerializer saved;
                    desc.save(field.OwnerIn(defaults), saved);
                    field.defaultText = DescribeSaved(*desc.type, desc.name, saved.GetRootNode());
                    CutToOneTooltipLine(field.defaultText);
                    prototype->fields.push_back(eastl::move(field));
                }
            }
        }
        return *_prototypes.emplace(meta.typeHash, eastl::move(prototype)).first->second;
    }

    Span<const ComponentFieldDifference> ComponentDefaults::Compare(IComponent& component) {
        const Prototype& prototype = PrototypeOf(component.GetTypeMeta());
        _differences.clear();
        _differences.reserve(prototype.fields.size());
        if (const TypedRef live = TypedRef::Of(component)) {
            for (const Field& field : prototype.fields) {
                if (field.HashIn(live) != field.defaultHash) {
                    _differences.push_back({field.desc->name, StringView(field.defaultText.data(), field.defaultText.size()), field.Resettable()});
                }
            }
        }
        return {_differences.data(), _differences.size()};
    }

    Optional<StringView> ComponentDefaults::DefaultText(IComponent& component, StringView field) {
        return DefaultText(component.GetTypeMeta(), field);
    }

    Optional<StringView> ComponentDefaults::DefaultText(const ClassMeta& type, StringView field) {
        const Field* const found = PrototypeOf(type).Find(field);
        if (found == nullptr) {
            return {};
        }
        return StringView(found->defaultText.data(), found->defaultText.size());
    }

    bool ComponentDefaults::Reset(IComponent& component, StringView field) {
        const Prototype& prototype = PrototypeOf(component.GetTypeMeta());
        const Field* const found = prototype.Find(field);
        const TypedRef live = TypedRef::Of(component);
        if (found == nullptr || !live || !found->Resettable() || found->HashIn(live) == found->defaultHash || !prototype.Restore(*found, live)) {
            return false;
        }
        component.OnPropertyWritten(found->desc->name);
        return true;
    }

    bool ComponentDefaults::ResetAll(IComponent& component) {
        const Prototype& prototype = PrototypeOf(component.GetTypeMeta());
        const TypedRef live = TypedRef::Of(component);
        if (!live) {
            return false;
        }
        SmallVector<StringView, kInlineResets> written;
        for (const Field& field : prototype.fields) {
            if (field.Resettable() && field.HashIn(live) != field.defaultHash && prototype.Restore(field, live)) {
                written.push_back(field.desc->name);
            }
        }
        for (const StringView name : written) {
            component.OnPropertyWritten(name);
        }
        return !written.empty();
    }

}  // namespace BECore

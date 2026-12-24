#include "SceneEntryExample.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneControlPutNew.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>

namespace BECore {

    namespace {

        constexpr StringView kElementsKey = "elements";
        /// The UI components of the first element of a canvas, as a property path
        constexpr StringView kFirstPartsPath = "elements[0].components";
        constexpr StringView kComponentsKey = "components";
        constexpr StringView kExamplePath = "example";

        Optional<String> EntryOf(const IComponent& component) {
            String text;
            JsonWriter writer(text);
            if (!WriteSceneComponentSnapshot(writer, component)) {
                return {};
            }
            return text;
        }

        Optional<String> ComponentExample(const ClassMeta& meta) {
            const auto component = AbstractFactory<IComponent>::GetInstance().Create(meta);
            if (!component) {
                return {};
            }
            Optional<String> text = EntryOf(*component);
            JsonTape tape;
            if (!text || !tape.Parse(*text).has_value() || !LoadNewComponent(meta, JsonView(tape, 0), kExamplePath, PoolNameMode::KnownOnly)) {
                return {};
            }
            return text;
        }

        /// The first item of the array @p key of @p object
        Optional<JsonView> FirstOf(JsonView object, StringView key) {
            if (const Optional<JsonView> list = object.Find(key)) {
                for (const JsonView item : list->Items()) {
                    return item;
                }
            }
            return {};
        }

        /// An element or, with @p isPart, a UI component has no entry of its own: it is read out of the entry of a canvas that holds it alone
        Optional<String> ElementExample(StringView typeName, bool isPart) {
            const IntrusivePtr<UICanvasComponent> canvas = New<UICanvasComponent>();
            const TypedRef object = TypedRef::Of(*canvas);
            if (!InsertListElement(object, kElementsKey, {}, isPart ? UIElement::GetStaticTypeName() : typeName) || (isPart && !InsertListElement(object, kFirstPartsPath, {}, typeName))) {
                return {};
            }
            const Optional<String> whole = EntryOf(*canvas);
            JsonTape tape;
            if (!whole || !tape.Parse(*whole).has_value()) {
                return {};
            }
            Optional<JsonView> entry = FirstOf(JsonView(tape, 0), kElementsKey);
            if (entry && isPart) {
                entry = FirstOf(*entry, kComponentsKey);
            }
            if (!entry || !CheckSingleElementEntry(*entry, isPart, kExamplePath) || !CheckNewElement(*entry, isPart, kExamplePath, PoolNameMode::KnownOnly)) {
                return {};
            }
            String text;
            JsonWriter writer(text);
            WriteJson(writer, *entry);
            return text;
        }

    }  // namespace

    Optional<String> MakeSceneEntryExample(StringView typeName) {
        if (const ClassMeta* const meta = AbstractFactory<IComponent>::GetInstance().FindMeta(typeName)) {
            return ComponentExample(*meta);
        }
        if (AbstractFactory<UIElement>::GetInstance().FindMeta(typeName) != nullptr) {
            return ElementExample(typeName, false);
        }
        if (AbstractFactory<UIComponent>::GetInstance().FindMeta(typeName) != nullptr) {
            return ElementExample(typeName, true);
        }
        return {};
    }

}  // namespace BECore

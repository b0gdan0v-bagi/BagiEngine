#include "SceneControlPutComponent.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControlPutRules.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kTypeKey = "type";
        constexpr StringView kEnabledField = "enabled";
        constexpr StringView kElementsKey = "elements";
        constexpr StringView kStyleField = "style";
        constexpr StringView kNameField = "name";

        /// A list of a canvas without its empty places, which a save leaves out
        template <typename T>
        SmallVector<T*, 8> Present(const Vector<IntrusivePtr<T>>& list) {
            SmallVector<T*, 8> present;
            for (const IntrusivePtr<T>& item : list) {
                if (item) {
                    present.push_back(item.Get());
                }
            }
            return present;
        }

        /// Whether the two lists hold elements of the same classes with UI components of the same classes, all the way down
        bool IsSameShape(const Vector<IntrusivePtr<UIElement>>& a, const Vector<IntrusivePtr<UIElement>>& b) {
            const auto left = Present(a);
            const auto right = Present(b);
            return left.size() == right.size() && eastl::equal(left.begin(), left.end(), right.begin(), [](const UIElement* x, const UIElement* y) {
                       const auto parts = Present(x->components);
                       const auto others = Present(y->components);
                       return x->GetTypeMeta() == y->GetTypeMeta() && parts.size() == others.size() &&
                              eastl::equal(parts.begin(), parts.end(), others.begin(), [](const UIComponent* p, const UIComponent* q) { return p->GetTypeMeta() == q->GetTypeMeta(); }) &&
                              IsSameShape(x->children, y->children);
                   });
        }

        class ComponentPlanner {
        public:
            ComponentPlanner(IComponent& live, StringView path, PoolNameMode names) : _live(live), _path(path), _names(names) {}

            std::expected<void, ControlError> Plan(JsonView live, JsonView given) {
                const StringView typeName = _live.GetTypeMeta().typeName;
                const AbstractFactory<IComponent>& factory = AbstractFactory<IComponent>::GetInstance();
                const IntrusivePtr<IComponent> baseline = factory.Create(typeName);
                const IntrusivePtr<IComponent> wanted = factory.Create(typeName);
                if (!baseline || !wanted) {
                    return std::unexpected(MakeSnapshotError(_path, Format("a component '{}' cannot be made from data", typeName)));
                }
                if (const auto loaded = Load(*baseline, live, *wanted, given); !loaded) {
                    return loaded;
                }
                _put.component = &_live;
                if (const auto planned = PlanFields(TypedRef::Of(_live), TypedRef::Of(*baseline), TypedRef::Of(*wanted), wanted.Get(), {}, {}, _path); !planned) {
                    return planned;
                }
                UICanvasComponent* const canvas = _live.Cast<UICanvasComponent>();
                if (canvas != nullptr && !IsSameMember(live, given, kElementsKey)) {
                    if (const auto planned = PlanElements(*canvas, *baseline->Cast<UICanvasComponent>(), *wanted->Cast<UICanvasComponent>()); !planned) {
                        return planned;
                    }
                }
                return {};
            }

            [[nodiscard]] ComponentPut& Result() {
                return _put;
            }

        private:
            static bool IsSameMember(JsonView a, JsonView b, StringView key) {
                const Optional<JsonView> left = a.Find(key);
                const Optional<JsonView> right = b.Find(key);
                return left && right ? JsonEquals(*left, *right) : !left && !right;
            }

            /// Loads the live entry into @p baseline and the given one into @p wanted, and refuses what only the given one is faulted for
            std::expected<void, ControlError> Load(IComponent& baseline, JsonView live, IComponent& wanted, JsonView given) {
                JsonDeserializer reader;
                reader.SetDiagnostics(DiagnosticsMode::Error);
                reader.SetPoolNameMode(_names);
                const auto load = [&reader](IComponent& component, JsonView entry) {
                    reader.Load(entry);
                    reader.NoteKnownKey(kTypeKey);
                    component.Deserialize(reader);
                    reader.FinishLoad();
                };
                load(baseline, live);
                Vector<DeserializeError> expected = reader.GetErrors();
                load(wanted, given);
                // What stays in `expected` below is a fault of the live entry that the given one no longer has
                const Vector<DeserializeError>& errors = reader.GetErrors();
                const DeserializeError* fresh = nullptr;
                for (const DeserializeError& error : errors) {
                    const auto found =
                        eastl::find_if(expected.begin(), expected.end(), [&error](const DeserializeError& other) { return other.path == error.path && other.errorMessage == error.errorMessage; });
                    if (found != expected.end()) {
                        expected.erase(found);
                    } else if (fresh == nullptr) {
                        fresh = &error;
                    }
                }
                // A full list has dropped findings, so nothing says that the others are all known
                if (fresh == nullptr && errors.size() >= ReaderLimits::kMaxRecordedErrors) {
                    fresh = &errors.front();
                }
                const bool refusedName = reader.HasRefusedName();
                if (fresh == nullptr && !refusedName) {
                    for (const DeserializeError& error : expected) {
                        const StringView path = error.path;
                        _unread.push_back(String(path.substr(0, path.find_first_of(".["))));
                    }
                    return {};
                }
                return std::unexpected(MakeLoadError(_path, fresh != nullptr ? fresh : errors.empty() ? nullptr : &errors.front(), refusedName));
            }

            /**
             * Appends to the edit what takes @p live from what @p baseline holds to what @p wanted holds. @p baseline is written on the way, to
             * see that the history can hold the values: it keeps them as XML text. @p component is @p wanted when it is the component itself.
             */
            std::expected<void, ControlError> PlanFields(const TypedRef& live, const TypedRef& baseline, const TypedRef& wanted, const IComponent* component, Optional<size_t> element, StringView part,
                                                         StringView path) {
                ReflectedEditState loaded;
                loaded.Capture(baseline, _layouts);
                Vector<ReflectedFieldChange> changes = loaded.Diff(wanted);
                if (component != nullptr) {
                    changes.erase(eastl::remove_if(changes.begin(), changes.end(), [component](const ReflectedFieldChange& change) { return !component->IsFieldSaved(change.field->name); }),
                                  changes.end());
                }
                for (const ReflectedFieldChange& change : changes) {
                    // The one hidden field a client writes
                    if (component != nullptr && change.field->name == kEnabledField) {
                        continue;
                    }
                    if (const auto writable = RequireWritable(*change.field, baseline, wanted, path); !writable) {
                        return writable;
                    }
                }
                ReflectedEditState given;
                given.Capture(wanted, _layouts);
                if (component != nullptr) {
                    // The given entry has the whole say over a field the baseline knows nothing of: one the live entry leaves out, or one it holds
                    // in a form that no reader takes
                    for (ReflectedFieldChange& differs : given.Diff(live)) {
                        const StringView name = differs.field->name;
                        const bool listed = eastl::any_of(changes.begin(), changes.end(), [&differs](const ReflectedFieldChange& change) { return change.field == differs.field; });
                        const bool known = _live.IsFieldSaved(name) && eastl::find(_unread.begin(), _unread.end(), name) == _unread.end();
                        if (listed || known || !component->IsFieldSaved(name)) {
                            continue;
                        }
                        if (const auto writable = RequireWritable(*differs.field, live, wanted, path); !writable) {
                            return writable;
                        }
                        changes.push_back({differs.field, eastl::move(differs.after), eastl::move(differs.before)});
                    }
                }
                for (const ReflectedFieldChange& change : changes) {
                    if (!LoadReflectedField(baseline, *change.field, change.after)) {
                        return NotHeld(path, change.field->name);
                    }
                }
                for (const ReflectedFieldChange& left : given.Diff(baseline)) {
                    if (eastl::any_of(changes.begin(), changes.end(), [&left](const ReflectedFieldChange& change) { return change.field == left.field; })) {
                        return NotHeld(path, left.field->name);
                    }
                }
                for (ReflectedFieldChange& change : changes) {
                    _put.edit.fields.push_back({element, part, change.field, eastl::move(change.before), eastl::move(change.after)});
                }
                return {};
            }

            static std::unexpected<ControlError> NotHeld(StringView path, StringView field) {
                return std::unexpected(MakeSnapshotError(Format("{}.{}", path, field), "the edit history cannot hold this value"));
            }

            std::expected<void, ControlError> PlanElements(UICanvasComponent& live, const UICanvasComponent& baseline, const UICanvasComponent& wanted) {
                const String path = Format("{}.{}", _path, kElementsKey);
                if (!IsSameShape(baseline._elements, live._elements) || !IsSameShape(wanted._elements, baseline._elements)) {
                    return std::unexpected(MakeSnapshotError(path, "the elements and UI components of a canvas cannot be added, removed or replaced yet"));
                }
                const auto before = Present(baseline._elements);
                const auto after = Present(wanted._elements);
                const auto now = Present(live._elements);
                const Vector<IntrusivePtr<UIElement>>& shown = live.GetRoot().children;
                for (size_t i = 0; i < now.size(); ++i) {
                    const auto found = eastl::find(shown.begin(), shown.end(), now[i]);
                    Optional<UIElementPath> place;
                    if (found != shown.end()) {
                        place.emplace();
                        place->push_back(static_cast<uint32_t>(found - shown.begin()));
                    }
                    if (const auto planned = PlanElement(*now[i], *before[i], *after[i], place, Format("{}[{}]", StringView(path), i)); !planned) {
                        return planned;
                    }
                }
                return {};
            }

            /// @p place is the path below the root of the live canvas; empty when the canvas no longer shows the element
            std::expected<void, ControlError> PlanElement(UIElement& live, UIElement& baseline, UIElement& wanted, const Optional<UIElementPath>& place, const String& path) {
                const size_t first = _put.edit.fields.size();
                const size_t element = _put.edit.elements.size();
                if (const auto planned = PlanFields(TypedRef::Of(live), TypedRef::Of(baseline), TypedRef::Of(wanted), nullptr, element, {}, path); !planned) {
                    return planned;
                }
                const auto parts = Present(live.components);
                const auto before = Present(baseline.components);
                const auto after = Present(wanted.components);
                for (size_t i = 0; i < parts.size(); ++i) {
                    const String partPath = Format("{}.components[{}]", StringView(path), i);
                    if (const auto planned = PlanFields(TypedRef::Of(*parts[i]), TypedRef::Of(*before[i]), TypedRef::Of(*after[i]), nullptr, element, parts[i]->GetTypeMeta().typeName, partPath);
                        !planned) {
                        return planned;
                    }
                }
                if (_put.edit.fields.size() != first) {
                    if (!place) {
                        return std::unexpected(MakeSnapshotError(path, "code took this element out of the canvas, so there is nothing to write it by"));
                    }
                    const auto isWritten = [&](StringView field) {
                        return eastl::any_of(_put.edit.fields.begin() + static_cast<ptrdiff_t>(first), _put.edit.fields.end(),
                                             [&](const EditedField& change) { return change.part.empty() && change.field->name == field; });
                    };
                    _put.edit.elements.push_back({*place, live.name, isWritten(kNameField) ? wanted.name : live.name, live.style.rect, isWritten(kStyleField) ? wanted.style.rect : live.style.rect});
                }
                const auto children = Present(live.children);
                const auto baselineChildren = Present(baseline.children);
                const auto wantedChildren = Present(wanted.children);
                size_t index = 0;
                for (size_t raw = 0; raw < live.children.size(); ++raw) {
                    if (!live.children[raw]) {
                        continue;
                    }
                    Optional<UIElementPath> below = place;
                    if (below) {
                        below->push_back(static_cast<uint32_t>(raw));
                    }
                    if (const auto planned = PlanElement(*children[index], *baselineChildren[index], *wantedChildren[index], below, Format("{}.children[{}]", StringView(path), index)); !planned) {
                        return planned;
                    }
                    ++index;
                }
                return {};
            }

            IComponent& _live;
            StringView _path;
            PoolNameMode _names;
            ReflectedFieldLayouts _layouts{&ComponentEditState::IsTreeField};
            ComponentPut _put;
            Vector<String> _unread;  // the fields of the component that only the load of the live entry faults
        };

    }  // namespace

    std::expected<void, ControlError> PlanComponentPut(IComponent& component, JsonView live, JsonView given, StringView path, PoolNameMode names, Vector<ComponentPut>& puts) {
        ComponentPlanner planner(component, path, names);
        if (const auto planned = planner.Plan(live, given); !planned) {
            return planned;
        }
        if (!planner.Result().edit.fields.empty()) {
            puts.push_back(eastl::move(planner.Result()));
        }
        return {};
    }

}  // namespace BECore

#include "SceneControlPutComponent.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControlPutNew.h>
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
        constexpr StringView kChildrenKey = "children";
        constexpr StringView kComponentsKey = "components";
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

        /// The entries of the list @p key of @p owner, an entry of a snapshot; none for a list that is not there, as a load reads it
        SmallVector<JsonView, 8> EntriesOf(JsonView owner, StringView key) {
            SmallVector<JsonView, 8> entries;
            for (const JsonView entry : owner.Find(key).value_or(JsonView()).Items()) {
                entries.push_back(entry);
            }
            return entries;
        }

        /// Whether two element entries, or two entries of UI components, are of one class
        bool IsSameClass(JsonView a, JsonView b) {
            // An element entry with no class is a plain element
            const auto classOf = [](JsonView entry) {
                String type(UIElement::GetStaticTypeName().data(), UIElement::GetStaticTypeName().size());
                if (const Optional<JsonView> member = entry.Find(kTypeKey)) {
                    static_cast<void>(member->ReadText(type));
                }
                return type;
            };
            return classOf(a) == classOf(b);
        }

        /// How the entries of a list of a canvas now and those a put gives pair up
        struct ListPairing {
            /// The same classes place by place: every element stays and is written. Else the equal ones at both ends stay and the others are replaced
            bool inPlace = false;
            size_t before = 0;
            size_t after = 0;
            size_t head = 0;
            size_t tail = 0;

            /// The place in the given list of the element that stays from the place @p index of the list now
            [[nodiscard]] Optional<size_t> PlaceOf(size_t index) const {
                if (inPlace || index < head) {
                    return index;
                }
                if (index >= before - tail && index < before) {
                    return index + after - before;
                }
                return {};
            }
        };

        ListPairing PairEntries(Span<const JsonView> now, Span<const JsonView> given) {
            ListPairing pairing{false, now.size(), given.size(), 0, 0};
            pairing.inPlace = now.size() == given.size() && eastl::equal(now.begin(), now.end(), given.begin(), &IsSameClass);
            if (pairing.inPlace) {
                return pairing;
            }
            const size_t shorter = eastl::min(now.size(), given.size());
            while (pairing.head < shorter && JsonEquals(now[pairing.head], given[pairing.head])) {
                ++pairing.head;
            }
            while (pairing.head + pairing.tail < shorter && JsonEquals(now[now.size() - 1 - pairing.tail], given[given.size() - 1 - pairing.tail])) {
                ++pairing.tail;
            }
            return pairing;
        }

        /**
         * @brief @p path, the place of a finding of the load of the canvas entry @p live, as the load of the entry @p given would name the same element;
         * nullopt for one that the put replaces
         */
        Optional<String> PlaceInGiven(StringView path, JsonView live, JsonView given) {
            String place;
            while (!path.empty()) {
                if (path.front() == '.') {
                    place.push_back('.');
                    path.remove_prefix(1);
                }
                const size_t open = path.find_first_of(".[");
                const StringView key = path.substr(0, open);
                const size_t close = path.find(']');
                const bool isList = key == kElementsKey || key == kChildrenKey || key == kComponentsKey;
                if (!isList || open == StringView::npos || path[open] != '[' || close == StringView::npos) {
                    break;
                }
                size_t index = 0;
                for (const char digit : path.substr(open + 1, close - open - 1)) {
                    index = index * 10 + static_cast<size_t>(digit - '0');
                }
                const auto now = EntriesOf(live, key);
                const auto wanted = EntriesOf(given, key);
                const Optional<size_t> moved = PairEntries({now.data(), now.size()}, {wanted.data(), wanted.size()}).PlaceOf(index);
                if (!moved || index >= now.size() || *moved >= wanted.size()) {
                    return {};
                }
                place.append(Format("{}[{}]", key, *moved));
                live = now[index];
                given = wanted[*moved];
                path.remove_prefix(close + 1);
            }
            place.append(path.data(), path.size());
            return place;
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
                UICanvasComponent* const canvas = _live.Cast<UICanvasComponent>();
                const bool changesElements = canvas != nullptr && !IsSameMember(live, given, kElementsKey);
                if (const Optional<JsonView> elements = given.Find(kElementsKey); changesElements && elements) {
                    if (const auto checked = CheckElementEntries(*elements, Format("{}.{}", _path, kElementsKey)); !checked) {
                        return checked;
                    }
                }
                if (const auto loaded = Load(*baseline, live, *wanted, given, canvas != nullptr); !loaded) {
                    return loaded;
                }
                if (const auto allowed = RequireMayDisableInPut(_live, _live.IsEnabled(), wanted->IsEnabled(), _path); !allowed) {
                    return allowed;
                }
                _put.component = &_live;
                if (const auto planned = PlanFields(TypedRef::Of(_live), TypedRef::Of(*baseline), TypedRef::Of(*wanted), wanted.Get(), {}, {}, _path); !planned) {
                    return planned;
                }
                if (changesElements) {
                    return PlanElements(*canvas, *baseline->Cast<UICanvasComponent>(), *wanted->Cast<UICanvasComponent>(), live, given);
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
            std::expected<void, ControlError> Load(IComponent& baseline, JsonView live, IComponent& wanted, JsonView given, bool isCanvas) {
                JsonDeserializer reader;
                reader.SetDiagnostics(DiagnosticsMode::Error);
                reader.SetPoolNameMode(_names);
                reader.SetDegreeTurns(true);
                const auto load = [&reader](IComponent& component, JsonView entry) {
                    reader.Load(entry);
                    reader.NoteKnownKey(kTypeKey);
                    component.Deserialize(reader);
                    reader.FinishLoad();
                };
                load(baseline, live);
                Vector<DeserializeError> expected;
                for (const DeserializeError& error : reader.GetErrors()) {
                    if (!isCanvas) {
                        expected.push_back(error);
                    } else if (const Optional<String> place = PlaceInGiven(error.path, live, given)) {
                        expected.push_back({*place, error.errorMessage, error.line});
                    }
                }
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

            std::expected<void, ControlError> PlanElements(UICanvasComponent& live, const UICanvasComponent& baseline, const UICanvasComponent& wanted, JsonView liveEntry, JsonView given) {
                const Vector<IntrusivePtr<UIElement>>& shown = live.GetRoot().children;
                const auto placeOf = [&](size_t raw) {
                    Optional<UIElementPath> place;
                    if (const auto found = eastl::find(shown.begin(), shown.end(), live._elements[raw]); found != shown.end()) {
                        place.emplace();
                        place->push_back(static_cast<uint32_t>(found - shown.begin()));
                    }
                    return place;
                };
                return PlanElementList(live._elements, baseline._elements, wanted._elements, liveEntry, given, kElementsKey, String(kElementsKey.data(), kElementsKey.size()),
                                       Format("{}.{}", _path, kElementsKey), placeOf);
            }

            /**
             * Pairs the list @p key of the element or canvas entry @p liveOwner with that of @p givenOwner: either @p stay plans each element that its
             * entry changes, or the list gets a put of its own
             *
             * @p live is the list of the canvas in the scene, @p baseline and @p wanted are the same list of the two loads. @p listPath is its property
             * path below the component, @p path names it in the snapshot.
             */
            template <typename T, typename TStay>
            std::expected<void, ControlError> PlanList(const Vector<IntrusivePtr<T>>& live, const Vector<IntrusivePtr<T>>& baseline, const Vector<IntrusivePtr<T>>& wanted, JsonView liveOwner,
                                                       JsonView givenOwner, StringView key, const String& listPath, const String& path, TStay&& stay) {
                if (IsSameMember(liveOwner, givenOwner, key)) {
                    return {};
                }
                const auto before = EntriesOf(liveOwner, key);
                const auto after = EntriesOf(givenOwner, key);
                const auto now = Present(live);
                const auto base = Present(baseline);
                const auto made = Present(wanted);
                if (now.size() != before.size() || base.size() != before.size()) {
                    return std::unexpected(MakeControlError(ControlErrors::kInternalError, "a canvas did not save an entry for each element of a list"));
                }
                if (made.size() != after.size()) {
                    return std::unexpected(MakeSnapshotError(path, "a load does not make an element of each entry of this list"));
                }
                SmallVector<size_t, 8> places;  // in `live`, of the elements that have an entry
                for (size_t raw = 0; raw < live.size(); ++raw) {
                    if (live[raw]) {
                        places.push_back(raw);
                    }
                }
                const ListPairing pairing = PairEntries({before.data(), before.size()}, {after.data(), after.size()});
                if (pairing.inPlace) {
                    for (size_t i = 0; i < before.size(); ++i) {
                        if (JsonEquals(before[i], after[i])) {
                            continue;
                        }
                        if (const auto planned = stay(places[i], *now[i], *base[i], *made[i], before[i], after[i], Format("{}[{}]", StringView(path), i)); !planned) {
                            return planned;
                        }
                    }
                    return {};
                }
                ElementListPut put{listPath, {}, pairing.head < places.size() ? places[pairing.head] : live.size(), {}};
                for (size_t i = before.size() - pairing.tail; i > pairing.head; --i) {
                    put.removed.push_back(places[i - 1]);
                }
                for (size_t i = pairing.head; i < after.size() - pairing.tail; ++i) {
                    if (const auto checked = CheckNewElement(after[i], eastl::is_same_v<T, UIComponent>, Format("{}[{}]", StringView(path), i), _names); !checked) {
                        return checked;
                    }
                    put.inserted.push_back(after[i]);
                }
                _put.lists.push_back(eastl::move(put));
                return {};
            }

            /// @p placeOf gives the path below the root of the live canvas of the element at a place of @p live; empty when the canvas does not show it
            template <typename TPlaceOf>
            std::expected<void, ControlError> PlanElementList(const Vector<IntrusivePtr<UIElement>>& live, const Vector<IntrusivePtr<UIElement>>& baseline,
                                                              const Vector<IntrusivePtr<UIElement>>& wanted, JsonView liveOwner, JsonView givenOwner, StringView key, const String& listPath,
                                                              const String& path, const TPlaceOf& placeOf) {
                return PlanList(live, baseline, wanted, liveOwner, givenOwner, key, listPath, path,
                                [&](size_t raw, UIElement& element, UIElement& base, UIElement& made, JsonView now, JsonView given, const String& entryPath) {
                                    return PlanElement(element, base, made, now, given, placeOf(raw), Format("{}[{}]", StringView(listPath), raw), entryPath);
                                });
            }

            /// @p place is the path below the root of the live canvas, empty when the canvas no longer shows the element; @p property its property path
            std::expected<void, ControlError> PlanElement(UIElement& live, UIElement& baseline, UIElement& wanted, JsonView liveEntry, JsonView given, const Optional<UIElementPath>& place,
                                                          const String& property, const String& path) {
                const size_t first = _put.edit.fields.size();
                const size_t element = _put.edit.elements.size();
                if (const auto planned = PlanFields(TypedRef::Of(live), TypedRef::Of(baseline), TypedRef::Of(wanted), nullptr, element, {}, path); !planned) {
                    return planned;
                }
                const auto planPart = [&](size_t /*raw*/, UIComponent& part, UIComponent& base, UIComponent& made, JsonView /*now*/, JsonView /*entry*/, const String& partPath) {
                    return PlanFields(TypedRef::Of(part), TypedRef::Of(base), TypedRef::Of(made), nullptr, element, part.GetTypeMeta().typeName, partPath);
                };
                if (const auto planned = PlanList(live.components, baseline.components, wanted.components, liveEntry, given, kComponentsKey, Format("{}.{}", StringView(property), kComponentsKey),
                                                  Format("{}.{}", StringView(path), kComponentsKey), planPart);
                    !planned) {
                    return planned;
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
                const auto placeOf = [&](size_t raw) {
                    Optional<UIElementPath> below = place;
                    if (below) {
                        below->push_back(static_cast<uint32_t>(raw));
                    }
                    return below;
                };
                return PlanElementList(live.children, baseline.children, wanted.children, liveEntry, given, kChildrenKey, Format("{}.{}", StringView(property), kChildrenKey),
                                       Format("{}.{}", StringView(path), kChildrenKey), placeOf);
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
        if (!planner.Result().edit.fields.empty() || !planner.Result().lists.empty()) {
            puts.push_back(eastl::move(planner.Result()));
        }
        return {};
    }

}  // namespace BECore

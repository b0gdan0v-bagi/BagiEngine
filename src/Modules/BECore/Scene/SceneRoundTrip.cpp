#include "SceneRoundTrip.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Widgets/ContentFindings.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kTypeKey = "type";
        constexpr StringView kNameKey = "name";
        /// The members of a node entry the comparison of its values leaves out: an id is not saved, an instance a save writes inline loses its link
        /// (`control-scene-api.md`, "Snapshots"), and the components and children are matched one by one
        constexpr Array<StringView, 4> kNodeMembersApart = {"id", kNodeSourceAttribute, kComponentsElementName, kChildrenElementName};
        constexpr size_t kNoMatch = std::numeric_limits<size_t>::max();

        constexpr StringView kLacking = "the saved form lacks it";
        constexpr StringView kExtra = "only the saved form has it";

        /// Where in the live scene a difference stands: the node (empty and id 0 for the scene's own fields) and the type of the component
        struct Place {
            String node;
            uint64_t id = 0;
            String component;
        };

        /// A scene without its nodes, which are compared one by one
        class SceneFieldsSerializer final : public JsonStreamSerializer {
        public:
            using JsonStreamSerializer::JsonStreamSerializer;

            bool BeginArray(StringView name, StringView elementName, size_t& count) override {
                if (IsAtRoot() && name == kNodesElementName) {
                    return false;
                }
                return JsonStreamSerializer::BeginArray(name, elementName, count);
            }
        };

        /**
         * @brief Matches two lists by the keys of their items and calls @p both(i, j), @p lacking(i) for an item of @p live with no match and
         * @p extra(j) for one of @p saved
         *
         * Lists of one length are matched place by place, so that a difference is named inside the item; else an item takes the first free one of its key.
         */
        template <typename TBoth, typename TLacking, typename TExtra>
        void MatchByKey(const Vector<String>& live, const Vector<String>& saved, TBoth&& both, TLacking&& lacking, TExtra&& extra) {
            Vector<size_t> matches(live.size(), kNoMatch);
            Vector<uint8_t> taken(saved.size(), 0);
            for (size_t i = 0; i < live.size(); ++i) {
                if (live.size() == saved.size()) {
                    matches[i] = i;
                } else {
                    for (size_t j = 0; j < saved.size(); ++j) {
                        if (taken[j] == 0 && saved[j] == live[i]) {
                            matches[i] = j;
                            break;
                        }
                    }
                }
                if (matches[i] != kNoMatch) {
                    taken[matches[i]] = 1;
                }
            }
            for (size_t i = 0; i < live.size(); ++i) {
                if (matches[i] != kNoMatch) {
                    both(i, matches[i]);
                } else {
                    lacking(i);
                }
            }
            for (size_t j = 0; j < saved.size(); ++j) {
                if (taken[j] == 0) {
                    extra(j);
                }
            }
        }

        Vector<JsonView> ItemsOf(JsonView array) {
            Vector<JsonView> items;
            items.reserve(array.Size());
            for (const JsonView item : array.Items()) {
                items.push_back(item);
            }
            return items;
        }

        /// What tells the items of a list apart: the type and the name of an object that has them (a canvas element), else the whole value
        String KeyOfItem(JsonView item) {
            const Optional<JsonView> type = item.Find(kTypeKey);
            const Optional<JsonView> name = item.Find(kNameKey);
            if (!type && !name) {
                return String(item.Raw());
            }
            return Format("{}\n{}", type.value_or(JsonView{}).Raw(), name.value_or(JsonView{}).Raw());
        }

        /// The string member `type` of @p entry, empty when it has none
        String TypeOf(JsonView entry) {
            String type;
            if (const Optional<JsonView> member = entry.Find(kTypeKey)) {
                member->ReadText(type);
            }
            return type;
        }

        Vector<const SceneNode*> AuthoredChildren(const SceneNode& node) {
            Vector<const SceneNode*> children;
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    children.push_back(child.Get());
                }
            }
            return children;
        }

        Vector<String> NamesOf(const Vector<const SceneNode*>& nodes) {
            Vector<String> names;
            names.reserve(nodes.size());
            for (const SceneNode* node : nodes) {
                names.emplace_back(node->GetName().ToStringView());
            }
            return names;
        }

        /// The comparison of a live scene with what was read of its saved form
        class RoundTrip {
        public:
            explicit RoundTrip(ContentFindings& findings) : _findings(findings) {}

            void CompareScene(const Scene& live, const Scene& saved) {
                if (live.GetTypeMeta() != saved.GetTypeMeta()) {
                    Add({}, kTypeKey, Format("the scene is a '{}', the saved form loads as a '{}'", live.GetTypeMeta().typeName, saved.GetTypeMeta().typeName));
                    return;
                }
                String liveText;
                String savedText;
                JsonTape liveTape;
                JsonTape savedTape;
                if (TakeFields(live, liveText, liveTape) && TakeFields(saved, savedText, savedTape)) {
                    CompareObjects(JsonView(liveTape, 0), JsonView(savedTape, 0), {}, {}, {});
                }
            }

            /// The authored nodes @p saved of the saved form against those of @p live, both below the node of the path @p parent, and so on down
            void CompareNodes(const Vector<const SceneNode*>& live, const Vector<const SceneNode*>& saved, StringView parent) {
                MatchByKey(
                    NamesOf(live), NamesOf(saved), [&](size_t i, size_t j) { CompareNode(*live[i], *saved[j]); }, [&](size_t i) { Add(PlaceOf(*live[i]), {}, "the saved form lacks the node"); },
                    [&](size_t j) {
                        Place place{String(parent), 0, {}};
                        if (!place.node.empty()) {
                            place.node += '/';
                        }
                        AppendSceneNodeSegment(place.node, *saved[j]);
                        Add(place, {}, "only the saved form has the node");
                    });
            }

        private:
            static Place PlaceOf(const SceneNode& node) {
                Place place;
                AppendSceneNodePath(place.node, node);
                place.id = node.GetRuntimeId();
                return place;
            }

            void Add(const Place& place, StringView field, StringView message) {
                ContentFinding finding;
                finding.node = place.node;
                finding.id = place.id;
                finding.component = place.component;
                finding.field = String(field);
                finding.kind = ContentFindingKind::RoundTrip;
                finding.message = String(message);
                _findings.Add(eastl::move(finding));
            }

            void AddUncompared(const Place& place, StringView why) {
                ContentFinding finding;
                finding.node = place.node;
                finding.id = place.id;
                finding.kind = ContentFindingKind::Unchecked;
                finding.severity = ContentSeverity::Warning;
                finding.message = Format("not compared with the saved form: {}", why);
                _findings.Add(eastl::move(finding));
            }

            bool TakeFields(const Scene& scene, String& text, JsonTape& tape) {
                JsonWriter writer(text);
                SceneFieldsSerializer serializer(writer);
                scene.Serialize(serializer);
                serializer.Finish();
                if (serializer.IsCut() || !writer.IsComplete() || !tape.Parse(text).has_value()) {
                    AddUncompared({}, "the fields of the scene cannot be written as JSON");
                    return false;
                }
                return true;
            }

            /// The snapshot entry of @p node without what is below it, so that a deep tree is never nested in one text
            bool TakeEntry(const SceneNode& node, const Place& place, String& text, JsonTape& tape) {
                JsonWriter writer(text);
                if (const auto written = WriteSceneNodeSnapshot(writer, node, 0); !written) {
                    AddUncompared(place, StringView(written.error().message));
                    return false;
                }
                if (!tape.Parse(text).has_value()) {
                    AddUncompared(place, "its snapshot entry is no JSON");
                    return false;
                }
                return true;
            }

            void CompareNode(const SceneNode& live, const SceneNode& saved) {
                const Place place = PlaceOf(live);
                String liveText;
                String savedText;
                JsonTape liveTape;
                JsonTape savedTape;
                if (TakeEntry(live, place, liveText, liveTape) && TakeEntry(saved, place, savedText, savedTape)) {
                    const JsonView liveEntry(liveTape, 0);
                    const JsonView savedEntry(savedTape, 0);
                    CompareObjects(liveEntry, savedEntry, place, {}, Span<const StringView>(kNodeMembersApart.data(), kNodeMembersApart.size()));
                    CompareComponents(liveEntry.Find(kComponentsElementName).value_or(JsonView{}), savedEntry.Find(kComponentsElementName).value_or(JsonView{}), place);
                }
                CompareNodes(AuthoredChildren(live), AuthoredChildren(saved), StringView(place.node));
            }

            /// The `components` of two node entries, matched by type
            void CompareComponents(JsonView live, JsonView saved, const Place& node) {
                const Vector<JsonView> liveItems = ItemsOf(live);
                const Vector<JsonView> savedItems = ItemsOf(saved);
                const auto typesOf = [](const Vector<JsonView>& items) {
                    Vector<String> types;
                    types.reserve(items.size());
                    for (const JsonView item : items) {
                        types.push_back(TypeOf(item));
                    }
                    return types;
                };
                const auto at = [&node](JsonView component) { return Place{node.node, node.id, TypeOf(component)}; };
                MatchByKey(
                    typesOf(liveItems), typesOf(savedItems), [&](size_t i, size_t j) { CompareObjects(liveItems[i], savedItems[j], at(liveItems[i]), {}, {}); },
                    [&](size_t i) { Add(at(liveItems[i]), {}, "the saved form lacks the component"); }, [&](size_t j) { Add(at(savedItems[j]), {}, "only the saved form has the component"); });
            }

            void CompareValues(JsonView live, JsonView saved, const Place& place, StringView field) {
                if (live.IsObject() && saved.IsObject()) {
                    CompareObjects(live, saved, place, field, {});
                } else if (live.IsArray() && saved.IsArray()) {
                    CompareArrays(live, saved, place, field);
                } else if (!JsonEquals(live, saved)) {
                    Add(place, field, Format("the scene has {}, the saved form reads back as {}", ShownClientText(live.Raw()), ShownClientText(saved.Raw())));
                }
            }

            /// Member by member, the ones named in @p apart left out. Objects of two types have no fields to compare: the type alone is the difference
            void CompareObjects(JsonView live, JsonView saved, const Place& place, StringView field, Span<const StringView> apart) {
                const auto below = [field](StringView key) { return field.empty() ? String(key) : Format("{}.{}", field, key); };
                const Optional<JsonView> liveType = live.Find(kTypeKey);
                const Optional<JsonView> savedType = saved.Find(kTypeKey);
                if (liveType && savedType && !JsonEquals(*liveType, *savedType)) {
                    CompareValues(*liveType, *savedType, place, StringView(below(kTypeKey)));
                    return;
                }
                const auto isApart = [apart](StringView key) { return eastl::find(apart.begin(), apart.end(), key) != apart.end(); };
                String key;
                uint32_t cursor = 0;
                for (const JsonMember& member : live.Members()) {
                    member.key.ReadText(key);
                    if (isApart(StringView(key))) {
                        continue;
                    }
                    if (const Optional<JsonView> other = saved.Find(StringView(key), cursor)) {
                        CompareValues(member.value, *other, place, StringView(below(StringView(key))));
                    } else {
                        Add(place, StringView(below(StringView(key))), kLacking);
                    }
                }
                cursor = 0;
                for (const JsonMember& member : saved.Members()) {
                    member.key.ReadText(key);
                    if (!isApart(StringView(key)) && !live.Find(StringView(key), cursor)) {
                        Add(place, StringView(below(StringView(key))), kExtra);
                    }
                }
            }

            void CompareArrays(JsonView live, JsonView saved, const Place& place, StringView field) {
                const Vector<JsonView> liveItems = ItemsOf(live);
                const Vector<JsonView> savedItems = ItemsOf(saved);
                const auto keysOf = [](const Vector<JsonView>& items) {
                    Vector<String> keys;
                    keys.reserve(items.size());
                    for (const JsonView item : items) {
                        keys.push_back(KeyOfItem(item));
                    }
                    return keys;
                };
                const auto at = [field](size_t index) { return Format("{}[{}]", field, index); };
                MatchByKey(
                    keysOf(liveItems), keysOf(savedItems), [&](size_t i, size_t j) { CompareValues(liveItems[i], savedItems[j], place, StringView(at(i))); },
                    [&](size_t i) { Add(place, StringView(at(i)), kLacking); }, [&](size_t j) { Add(place, StringView(at(j)), kExtra); });
            }

            ContentFindings& _findings;
        };

        /// The errors of the read of the saved form at the node @p node that @p reported does not hold
        void AddNewReadErrors(ContentFindings& findings, StringView node, const Vector<DeserializeError>& errors, const Vector<SceneReadError>& reported) {
            for (const DeserializeError& error : errors) {
                const bool known = eastl::any_of(reported.begin(), reported.end(), [&](const SceneReadError& earlier) {
                    return StringView(earlier.node) == node && earlier.error.path == error.path && earlier.error.errorMessage == error.errorMessage;
                });
                if (known) {
                    continue;
                }
                ContentFinding finding;
                finding.node = String(node);
                finding.kind = ContentFindingKind::RoundTrip;
                const String what = error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage);
                finding.message = Format("the saved form does not load: {}", what);
                findings.Add(eastl::move(finding));
            }
        }

    }  // namespace

    void CheckSceneRoundTrip(Scene& scene, pugi::xml_node savedScene, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, const Vector<SceneReadError>& reported, ContentFindings& findings) {
        const String what = Format("Content check: the saved form of scene '{}'", scene.GetName().CStr());
        const DetachedSceneFields fields = ReadSceneFieldsDetached(savedScene, diagnostics);
        AddNewReadErrors(findings, {}, fields.errors, reported);

        const Vector<DetachedNode> read = ReadSceneNodesDetached(savedScene, loader, diagnostics, StringView(what));
        Vector<const SceneNode*> saved;
        for (const DetachedNode& node : read) {
            if (node.node) {
                AddNewReadErrors(findings, StringView(node.path), node.errors, reported);
                saved.push_back(node.node.Get());
            } else {
                ContentFinding finding;
                finding.kind = ContentFindingKind::RoundTrip;
                finding.message = Format("the saved form holds the node reference '{}', which cannot be used: {}", ShownClientText(StringView(node.ref)), node.expansionError);
                findings.Add(eastl::move(finding));
            }
        }

        RoundTrip trip(findings);
        trip.CompareScene(scene, *fields.scene);
        trip.CompareNodes(AuthoredChildren(scene.GetRootNode()), saved, {});
    }

}  // namespace BECore

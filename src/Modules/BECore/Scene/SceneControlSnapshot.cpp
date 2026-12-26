#include "SceneControlSnapshot.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        constexpr StringView kIdKey = "id";
        constexpr StringView kTypeKey = "type";

        /// The largest `depth` a request names; the writer cannot nest even a fraction of it
        constexpr size_t kLargestDepthParam = static_cast<size_t>(std::numeric_limits<int32_t>::max());

        /// Where the value of a member of a snapshot entry comes from
        CORE_ENUM(SnapshotSource, uint8_t, Saved, Id, Type, Components, Children)

        struct SnapshotMember {
            String key;
            SnapshotSource source = SnapshotSource::Saved;
            JsonView value;  // of a Saved one
        };

        using SnapshotMembers = SmallVector<SnapshotMember, 16>;

        ControlError TooLarge(StringView why) {
            return MakeControlError(SceneControlErrors::kSnapshotTooLarge, Format("the snapshot {}: pass 'depth' or name a deeper node", why));
        }

        std::unexpected<ControlError> TooDeep() {
            return std::unexpected(TooLarge("is deeper than JSON may nest here"));
        }

        /// A node without its two tree lists, whose shape in a snapshot is not the saved one: no subtree is serialized once per node above it
        class NodeFieldsSerializer final : public JsonStreamSerializer {
        public:
            using JsonStreamSerializer::JsonStreamSerializer;

            bool BeginArray(StringView name, StringView elementName, size_t& count) override {
                if (IsAtRoot() && (name == kComponentsElementName || name == kChildrenElementName)) {
                    return false;
                }
                return JsonStreamSerializer::BeginArray(name, elementName, count);
            }
        };

        /// What @p object saves through @p TSerializer, as the members of one object taped over @p text
        template <typename TSerializer, typename TObject>
        std::expected<void, ControlError> SaveToTape(const TObject& object, String& text, JsonTape& tape) {
            JsonWriter scratch(text);
            TSerializer serializer(scratch);
            object.Serialize(serializer);
            serializer.Finish();
            if (serializer.IsCut()) {
                return TooDeep();
            }
            if (!scratch.IsComplete() || !tape.Parse(text).has_value()) {
                return std::unexpected(MakeControlError(ControlErrors::kInternalError, Format("'{}' did not save a JSON object", object.GetTypeMeta().typeName)));
            }
            return {};
        }

        std::unexpected<ControlError> NameTaken(StringView kind, StringView typeName, StringView field) {
            return std::unexpected(MakeControlError(ControlErrors::kInternalError, Format("the {} '{}' saves a field '{}', a name its snapshot entry uses itself", kind, typeName, field)));
        }

        /// Writes the entries of a tree. An error leaves the writer half written
        class SnapshotWriter {
        public:
            explicit SnapshotWriter(JsonWriter& writer) : _writer(writer) {}

            /// True once children were left out by the depth
            [[nodiscard]] bool IsTruncated() const {
                return _truncated;
            }

            std::expected<void, ControlError> WriteRoot(const SceneNode& root, size_t levels) {
                SnapshotMembers members;
                AddChildrenMember(members, root, levels);
                return WriteObject(members, root, levels);
            }

            std::expected<void, ControlError> WriteNode(const SceneNode& node, size_t levels) {
                const StringView typeName = node.GetTypeMeta().typeName;
                const bool isSubclass = node.GetTypeMeta() != SceneNode::GetStaticTypeMeta();
                String text;
                JsonTape tape;
                if (const auto saved = SaveToTape<NodeFieldsSerializer>(node, text, tape); !saved) {
                    return saved;
                }
                SnapshotMembers members;
                for (const JsonMember& member : JsonView(tape, 0).Members()) {
                    SnapshotMember entry{{}, SnapshotSource::Saved, member.value};
                    member.key.ReadText(entry.key);
                    const StringView key = entry.key;
                    if (key == kIdKey || key == kTypeKey || key == kComponentsElementName || key == kChildrenElementName) {
                        return NameTaken("node", typeName, key);
                    }
                    if ((key == kNodeSourceAttribute || key == kNodeRefIdAttribute || key == kNodeInstanceIdAttribute) && member.value.TextEquals("")) {
                        continue;
                    }
                    members.push_back(std::move(entry));
                }
                members.push_back({String(kIdKey), SnapshotSource::Id, {}});
                members.push_back({String(kComponentsElementName), SnapshotSource::Components, {}});
                if (isSubclass) {
                    members.push_back({String(kTypeKey), SnapshotSource::Type, {}});
                }
                AddChildrenMember(members, node, levels);
                return WriteObject(members, node, levels);
            }

            std::expected<void, ControlError> WriteComponent(const IComponent& component) {
                const StringView typeName = component.GetTypeMeta().typeName;
                String text;
                JsonTape tape;
                if (const auto saved = SaveToTape<JsonStreamSerializer>(component, text, tape); !saved) {
                    return saved;
                }
                SnapshotMembers members;
                for (const JsonMember& member : JsonView(tape, 0).Members()) {
                    SnapshotMember entry{{}, SnapshotSource::Saved, member.value};
                    member.key.ReadText(entry.key);
                    if (!component.IsFieldSaved(entry.key)) {
                        continue;
                    }
                    if (StringView(entry.key) == kTypeKey) {
                        return NameTaken("component", typeName, kTypeKey);
                    }
                    members.push_back(std::move(entry));
                }
                members.push_back({String(kTypeKey), SnapshotSource::Type, {}});
                if (!CanNest()) {
                    return TooDeep();
                }
                Sort(members);
                _writer.BeginObject();
                for (const SnapshotMember& member : members) {
                    _writer.Key(member.key);
                    if (member.source == SnapshotSource::Type) {
                        _writer.Value(typeName);
                    } else if (const auto written = WriteValue(member.value); !written) {
                        return written;
                    }
                }
                _writer.EndObject();
                return {};
            }

        private:
            [[nodiscard]] bool CanNest() const {
                return _writer.GetDepth() < JsonWriter::kMaxDepth;
            }

            /// The `children` member of @p node, unless @p levels cuts the ones a save would keep
            void AddChildrenMember(SnapshotMembers& members, const SceneNode& node, size_t levels) {
                const bool hasAuthored = eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [](const IntrusivePtr<SceneNode>& child) { return !child->IsGenerated(); });
                if (hasAuthored && levels == 0) {
                    _truncated = true;
                    return;
                }
                members.push_back({String(kChildrenElementName), SnapshotSource::Children, {}});
            }

            std::expected<void, ControlError> WriteValue(JsonView value) {
                // WriteJsonSorted() would put null where the writer cannot go
                if (IsJsonNestedDeeperThan(value.Raw(), JsonWriter::kMaxDepth - _writer.GetDepth())) {
                    return TooDeep();
                }
                WriteJsonSorted(_writer, value);
                return {};
            }

            /// The object of @p members in byte order of their keys; @p levels is what is left below @p node
            std::expected<void, ControlError> WriteObject(SnapshotMembers& members, const SceneNode& node, size_t levels) {
                if (!CanNest()) {
                    return TooDeep();
                }
                Sort(members);
                _writer.BeginObject();
                for (const SnapshotMember& member : members) {
                    _writer.Key(member.key);
                    std::expected<void, ControlError> written;
                    switch (member.source) {
                        case SnapshotSource::Saved:
                            written = WriteValue(member.value);
                            break;
                        case SnapshotSource::Id:
                            _writer.Value(node.GetRuntimeId());
                            break;
                        case SnapshotSource::Type:
                            _writer.Value(node.GetTypeMeta().typeName);
                            break;
                        case SnapshotSource::Components:
                            written = WriteComponents(node);
                            break;
                        case SnapshotSource::Children:
                            written = WriteChildren(node, levels);
                            break;
                    }
                    if (!written) {
                        return written;
                    }
                }
                _writer.EndObject();
                return {};
            }

            static void Sort(SnapshotMembers& members) {
                eastl::sort(members.begin(), members.end(), [](const SnapshotMember& a, const SnapshotMember& b) { return StringView(a.key) < StringView(b.key); });
            }

            std::expected<void, ControlError> WriteChildren(const SceneNode& node, size_t levels) {
                if (!CanNest()) {
                    return TooDeep();
                }
                _writer.BeginArray();
                for (const auto& child : node.GetChildren()) {
                    if (child->IsGenerated()) {
                        continue;
                    }
                    if (const auto written = WriteNode(*child, levels - 1); !written) {
                        return written;
                    }
                }
                _writer.EndArray();
                return {};
            }

            std::expected<void, ControlError> WriteComponents(const SceneNode& node) {
                if (!CanNest()) {
                    return TooDeep();
                }
                _writer.BeginArray();
                for (const auto& component : node.GetComponents()) {
                    if (const auto written = WriteComponent(*component); !written) {
                        return written;
                    }
                }
                _writer.EndArray();
                return {};
            }

            JsonWriter& _writer;
            bool _truncated = false;
        };

        void HandleSceneSnapshot(ControlCall& call, SceneProvider& activeScene) {
            Optional<SceneNodeRef> ref;
            if (const Optional<JsonView> node = FindParam(call.Params(), "node"); node && !node->IsNull()) {
                auto read = RequireParamNode(call.Params());
                if (!read) {
                    call.Fail(read.error());
                    return;
                }
                ref = std::move(*read);
            }
            const auto depth = ReadParamCount(call.Params(), "depth", SceneSnapshotLimits::kAllLevels, 0, kLargestDepthParam);
            if (!depth) {
                call.Fail(depth.error());
                return;
            }
            const auto scene = RequireActiveScene(activeScene);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            NamedSceneNode named;  // the id 0 and the empty path are how the answer names the root
            if (ref) {
                auto found = RequireSceneNode(**scene, std::move(*ref));
                if (!found) {
                    call.Fail(found.error());
                    return;
                }
                named = std::move(*found);
            }
            String snapshot;
            JsonWriter snapshotWriter(snapshot);
            const auto truncated = named.node != nullptr ? WriteSceneNodeSnapshot(snapshotWriter, *named.node, *depth) : WriteSceneRootSnapshot(snapshotWriter, (*scene)->GetRootNode(), *depth);
            if (!truncated) {
                call.Fail(truncated.error());
                return;
            }
            if (snapshot.size() > SceneSnapshotLimits::kMaxBytes) {
                call.Fail(TooLarge(Format("is {} bytes, over {}", snapshot.size(), SceneSnapshotLimits::kMaxBytes)));
                return;
            }
            if (IsJsonNestedDeeperThan(snapshot, SceneSnapshotLimits::kMaxNesting)) {
                call.Fail(TooLarge(Format("nests deeper than {} levels", SceneSnapshotLimits::kMaxNesting)));
                return;
            }
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("id", named.id);
                writer.Member("node", StringView(named.path));
                writer.Member("scene", (*scene)->GetName());
                writer.Key("snapshot");
                writer.Raw(snapshot);
                writer.Member("truncated", *truncated);
                writer.EndObject();
            });
        }

    }  // namespace

    std::expected<bool, ControlError> WriteSceneNodeSnapshot(JsonWriter& writer, const SceneNode& node, size_t depth) {
        SnapshotWriter snapshot(writer);
        if (const auto written = snapshot.WriteNode(node, depth); !written) {
            return std::unexpected(written.error());
        }
        return snapshot.IsTruncated();
    }

    std::expected<bool, ControlError> WriteSceneRootSnapshot(JsonWriter& writer, const SceneNode& root, size_t depth) {
        SnapshotWriter snapshot(writer);
        if (const auto written = snapshot.WriteRoot(root, depth); !written) {
            return std::unexpected(written.error());
        }
        return snapshot.IsTruncated();
    }

    bool WriteSceneComponentSnapshot(JsonWriter& writer, const IComponent& component) {
        SnapshotWriter snapshot(writer);
        return snapshot.WriteComponent(component).has_value();
    }

    void RegisterSceneSnapshotControl(ControlService& service, SceneProvider activeScene) {
        service.RegisterHandler("scene_snapshot", [find = std::move(activeScene)](ControlCall& call) mutable { HandleSceneSnapshot(call, find); });
        service.DescribeMethod("scene_snapshot", {"A node of the active scene, or the whole scene, as the JSON a save would keep, with runtime ids",
                                                  {{"node", "any", false, "The path (a string) or the id (an integer) of a node; without it or null, the scene from its root"},
                                                   {"depth", "integer", false, "Levels below that node, all without it; 0 is the node alone"}},
                                                  /*quiet=*/true});
    }

}  // namespace BECore

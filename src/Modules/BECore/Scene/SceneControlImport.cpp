#include "SceneControlImport.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfLayout.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlImportAnswers.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneLayoutApply.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlImportAnswers.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kFileParam = "file";
        constexpr StringView kNameParam = "name";
        constexpr StringView kAssetsFolder = "assets/";
        constexpr StringView kLayoutExtension = ".glb";

        /// What the handler of one registration holds
        struct ImportSource : RefCounted {
            ImportSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory& edits, const FileSystem& fileSystem)
                : find(std::move(provider)), authoring(std::move(authoringProvider)), history(edits), files(fileSystem) {}

            SceneProvider find;
            SceneAuthoringProvider authoring;
            SceneEditHistory& history;
            const FileSystem& files;
        };

        /// The params of a call, checked on their own
        struct ImportRequest {
            String file;
            String name;  // of the layout root
            Optional<SceneNodeRef> parent;
        };

        std::unexpected<ControlError> BadLayout(String message) {
            return std::unexpected(MakeControlError(SceneControlErrors::kBadLayout, std::move(message)));
        }

        std::expected<ImportRequest, ControlError> ReadRequest(JsonView params) {
            ImportRequest request;
            auto file = RequireParamString(params, kFileParam);
            if (!file) {
                return std::unexpected(std::move(file.error()));
            }
            request.file = std::move(*file);
            const StringView path = request.file;
            if (!IsConfinedVirtualPath(path) || !path.starts_with(kAssetsFolder) || !path.ends_with(kLayoutExtension)) {
                return RefuseInvalidParams(Format("'{}' has to be the virtual path of a {} file under {}", kFileParam, kLayoutExtension, kAssetsFolder));
            }
            const bool named = FindParam(params, kNameParam).has_value();
            if (named) {
                auto name = RequireParamString(params, kNameParam);
                if (!name) {
                    return std::unexpected(std::move(name.error()));
                }
                request.name = std::move(*name);
            } else {
                const StringView stem = PathStem(path);
                request.name.assign(stem.data(), stem.size());
            }
            if (const auto valid = CheckClientNodeName(request.name); !valid) {
                return RefuseInvalidParams(named ? Format("'{}' {}", kNameParam, valid.error())
                                                 : Format("without '{}' the layout root takes the name of the file, which {}", kNameParam, valid.error()));
            }
            auto parent = ReadParamParent(params);
            if (!parent) {
                return std::unexpected(std::move(parent.error()));
            }
            request.parent = std::move(*parent);
            return request;
        }

        /// The layout of @p file, whose nodes may all be named so in a scene
        std::expected<LayoutData, ControlError> ReadLayout(const FileSystem& files, StringView file) {
            const String shown = ShownClientText(file);
            const Path path = files.ResolvePath(file);
            if (path.Empty()) {
                return BadLayout(Format("there is no file '{}'", shown));
            }
            const auto bytes = ReadFileBytes(path.View());
            if (!bytes) {
                return BadLayout(Format("'{}' cannot be read", shown));
            }
            auto layout = ReadGlbLayout({bytes->data(), bytes->size()});
            if (!layout) {
                return BadLayout(Format("'{}': {}", shown, layout.error()));
            }
            for (const LayoutNode& node : layout->nodes) {
                if (const auto valid = CheckClientNodeName(node.name); !valid) {
                    return BadLayout(Format("'{}': the name of the node '{}' {}", shown, ShownClientText(node.name), valid.error()));
                }
            }
            return std::move(*layout);
        }

        /// The first child of @p parent called @p name, null when there is none
        SceneNode* FindChild(const SceneNode& parent, StringView name) {
            for (const auto& child : parent.GetChildren()) {
                if (child->GetName().ToStringView() == name) {
                    return child.Get();
                }
            }
            return nullptr;
        }

        Vector<String> PathsOf(Span<SceneNode* const> nodes) {
            Vector<String> paths;
            paths.reserve(nodes.size());
            for (const SceneNode* node : nodes) {
                AppendSceneNodePath(paths.emplace_back(), *node);
            }
            return paths;
        }

        void Reply(ControlCall& call, const SceneLayoutChanges& changes, Span<SceneNode* const> kept, Vector<LayoutSkip>& skipped) {
            SceneImportLayoutAnswer answer;
            answer.added = PathsOf(changes.added);
            answer.changed = changes.changed;
            answer.id = changes.root->GetRuntimeId();
            answer.kept = PathsOf(kept);
            AppendSceneNodePath(answer.node, *changes.root);
            answer.skipped.reserve(skipped.size());
            for (LayoutSkip& skip : skipped) {
                SceneImportSkipAnswer& line = answer.skipped.emplace_back();
                line.name = std::move(skip.node);
                line.reason = std::move(skip.reason);
            }
            answer.updated = PathsOf(changes.updated);
            call.ReplyObject(answer);
        }

        void HandleSceneImportLayout(ControlCall& call, ControlService& service, ImportSource& source) {
            auto request = ReadRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto parent = RequireParentNode(**scene, std::move(request->parent));
            if (!parent) {
                call.Fail(parent.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(*parent); !authored) {
                call.Fail(authored.error());
                return;
            }
            SceneNode* const root = FindChild(*parent->node, request->name);
            if (root != nullptr) {
                if (const auto authored = RequireAuthoredNode({root, root->GetRuntimeId(), request->name}); !authored) {
                    call.Fail(authored.error());
                    return;
                }
            }
            auto layout = ReadLayout(source.files, request->file);
            if (!layout) {
                call.Fail(layout.error());
                return;
            }
            const SceneLayoutMatch match = MatchSceneLayout(root, *layout);
            if (const auto fits = RequireDepth(*parent->node, ImportedHeight(*layout, match)); !fits) {
                call.Fail(fits.error());
                return;
            }

            const Vector<PlannedMove> moves = LayoutMoves(root, *layout, match);
            Vector<FollowedReference> followed;
            if (!moves.empty()) {
                const auto nodeFiles = [](StringView path, pugi::xml_document& out, String& error) { return CoreManager::GetNodeFileImages().MakeLoader()(path, out, error); };
                // The import takes no node and no component out, and writes no reference field
                auto broken = CollectReferencesBrokenByMoves(**scene, {moves.data(), moves.size()}, nodeFiles, [](const FollowedReference&) { return false; });
                if (!broken) {
                    call.Fail(ControlErrors::kInvalidParams, Format("the import cannot move its nodes: {}", broken.error()));
                    return;
                }
                followed = std::move(*broken);
            }

            // Nothing can refuse from here on but a new name the pool lacks, and outside the authoring mode none goes in
            const bool authoring = source.authoring && source.authoring();
            PoolString rootName;
            if (root == nullptr) {
                const auto pooled = RequireClientName(request->name, authoring);
                if (!pooled) {
                    call.Fail(pooled.error());
                    return;
                }
                rootName = *pooled;
            }
            Vector<PoolString> names(layout->nodes.size());
            for (size_t i = 0; i < names.size(); ++i) {
                if (match.matched[i] != nullptr) {
                    continue;
                }
                const auto pooled = RequireClientName(layout->nodes[i].name, authoring);
                if (!pooled) {
                    call.Fail(pooled.error());
                    return;
                }
                names[i] = *pooled;
            }

            const StringView extensions[] = {kLayoutExtension};
            const Vector<PoolString> files = source.files.EnumerateFiles(MountPoints::assets, extensions);
            Vector<PoolString> models;
            FindLayoutModels(*layout, {files.data(), files.size()}, models, layout->skipped);

            const SceneLayoutImport import{*layout, *parent->node, root, rootName, {match.matched.data(), match.matched.size()}, {names.data(), names.size()}, {models.data(), models.size()},
                                           followed};
            SceneLayoutChanges changes = ApplySceneLayout(**scene, source.history, import, Format("Import layout {}", request->name));
            // Ahead of the failure too: what went in stays, and the editor and the journal have to hear of it
            if (changes.changed) {
                for (const SceneLayoutTouch& touch : changes.touches) {
                    service.ReportTouch(touch.node, touch.component, touch.field);
                }
                SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            }
            if (!changes.complete) {
                call.Fail(ControlErrors::kInternalError, "a part of the layout was not written; scene_snapshot shows what holds now");
                return;
            }
            for (LayoutSkip& skip : changes.skipped) {
                layout->skipped.push_back(std::move(skip));
            }
            Reply(call, changes, {match.kept.data(), match.kept.size()}, layout->skipped);
        }

    }  // namespace

    void RegisterSceneImportControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history, const FileSystem& files) {
        const IntrusivePtr<ImportSource> source = New<ImportSource>(std::move(activeScene), std::move(authoring), history, files);
        service.RegisterHandler("scene_import_layout", [&service, source](ControlCall& call) { HandleSceneImportLayout(call, service, *source); });
        service.DescribeMethod("scene_import_layout", {"Makes the nodes of a layout .glb in the active scene, under a node named after it, as one undoable edit",
                                                       {{"file", "string", true, "The virtual path of the layout file under assets/, ending .glb"},
                                                        {"parent", "any", false, "The path or the id of the parent of the layout root; the scene root without it or when null"},
                                                        {"name", "string", false, "The name of the layout root; the name of the file without it"}}});
    }

}  // namespace BECore

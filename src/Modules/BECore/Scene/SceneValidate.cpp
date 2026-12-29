#include "SceneValidate.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Cook/DocumentCook.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/Scene/SceneRoundTrip.h>
#include <BECore/Scene/SceneUnloadedReferences.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/Widgets/ContentFindings.h>

namespace BECore {

    namespace {

        constexpr StringView kSourceRefField = "sourceRef";
        constexpr StringView kScreenSourceField = "source";
        constexpr StringView kScreenExtension = ".ui.xml";

        /// Where a finding of a node stands
        struct NodePlace {
            String path;
            uint64_t id = 0;
        };

        NodePlace PlaceOfLive(const SceneNode& node) {
            NodePlace place;
            AppendSceneNodePath(place.path, node);
            place.id = node.GetRuntimeId();
            return place;
        }

        /// A finding at the node of @p place, with no component and no field yet
        ContentFinding AtNode(const NodePlace& place, ContentFindingKind kind, ContentSeverity severity) {
            ContentFinding finding;
            finding.node = place.path;
            finding.id = place.id;
            finding.kind = kind;
            finding.severity = severity;
            return finding;
        }

        ContentFinding AtComponent(const NodePlace& place, const IComponent& component, StringView field, ContentFindingKind kind, ContentSeverity severity) {
            ContentFinding finding = AtNode(place, kind, severity);
            finding.component = String(component.GetTypeMeta().typeName.data());
            finding.field = String(field);
            return finding;
        }

        /// Starts the message with which component it is of: one with an instance label is named by it, and one of several of its class by its index too
        void NameInstance(ContentFinding& finding, const SceneNode& node, const IComponent& component) {
            const StringView type = component.GetTypeMeta().typeName;
            size_t index = 0;
            size_t count = 0;
            for (const auto& other : node.GetComponents()) {
                if (other.Get() == &component) {
                    index = count;
                }
                if (other->GetTypeMeta().typeName == type) {
                    ++count;
                }
            }
            const StringView label = component.GetInstanceLabel();
            if (count > 1) {
                finding.message = Format("{} at index {}, '{}': {}", type, index, ShownClientText(label), finding.message);
            } else if (!label.empty()) {
                finding.message = Format("{} '{}': {}", type, ShownClientText(label), finding.message);
            }
        }

        /// What a load of a part of the file said, at the node path @p node (empty for the scene's own fields)
        void AddReadFindings(ContentFindings& findings, StringView node, const Vector<DeserializeError>& read, ContentSeverity severity) {
            for (const DeserializeError& error : read) {
                ContentFinding finding;
                finding.node = String(node);
                finding.kind = ContentFindingKind::Read;
                finding.severity = severity;
                finding.message = error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage);
                findings.Add(eastl::move(finding));
            }
        }

        /// A finding per reference nested in @p read that a load drops and per patch it skips or places elsewhere. @p subject stands before each message
        void AddNestedFindings(ContentFindings& findings, const DetachedNode& read, StringView subject, StringView lacking) {
            for (const String& error : read.nestedErrors) {
                ContentFinding finding;
                finding.node = read.path;
                finding.kind = ContentFindingKind::Dropped;
                finding.message = Format("{}{}, so the {} lacks that nested node", subject, error, lacking);
                findings.Add(eastl::move(finding));
            }
            for (const String& warning : read.expansionWarnings) {
                ContentFinding finding;
                finding.node = read.path;
                finding.kind = ContentFindingKind::Read;
                finding.severity = ContentSeverity::Warning;
                finding.message = Format("{}{}", subject, warning);
                findings.Add(eastl::move(finding));
            }
        }

        /// What the `<scene>` @p sceneEl of the file holds that a load of it refuses, does not know or drops. Returns the errors among the findings of the reads
        Vector<SceneReadError> CheckSceneElement(pugi::xml_node sceneEl, const Scene& scene, const FileSystem& files, ContentFindings& findings) {
            const DiagnosticsMode diagnostics = ConfigManager::GetDiagnostics();
            Vector<SceneReadError> errors;
            const auto add = [&findings, &errors](StringView node, const Vector<DeserializeError>& readErrors, const Vector<DeserializeError>& readWarnings) {
                AddReadFindings(findings, node, readErrors, ContentSeverity::Error);
                AddReadFindings(findings, node, readWarnings, ContentSeverity::Warning);
                for (const DeserializeError& error : readErrors) {
                    errors.push_back({String(node), error});
                }
            };
            const DetachedSceneFields fields = ReadSceneFieldsDetached(sceneEl, diagnostics);
            add({}, fields.errors, fields.warnings);

            const NodeFileLoader loader = MakeFileSystemNodeLoader(files);
            const String what = Format("Content check: scene '{}'", scene.GetName().CStr());
            for (const DetachedNode& read : ReadSceneNodesDetached(sceneEl, loader, diagnostics, StringView(what))) {
                if (!read.node) {
                    ContentFinding finding;
                    finding.kind = ContentFindingKind::Dropped;
                    finding.message = Format("the node reference '{}' cannot be used, so the scene lacks the node (a save keeps the line): {}", ShownClientText(read.ref), read.expansionError);
                    findings.Add(eastl::move(finding));
                    continue;
                }
                // Of a node written inline, the messages below name the nested reference alone
                const String subject = read.ref.empty() ? String() : Format("the node reference '{}': ", ShownClientText(read.ref));
                AddNestedFindings(findings, read, StringView(subject), "scene");
                add(StringView(read.path), read.errors, read.warnings);
            }
            return errors;
        }

        /// What is wrong with @p text, SceneConfig as a save of @p scene writes it: what a load of it does not give back and, with `cook`, what its cook finds
        void CheckSavedText(Scene& scene, StringView text, const FileSystem& files, bool cook, const Vector<SceneReadError>& reported, ContentFindings& findings) {
            XmlDocument saved;
            const pugi::xml_node rootEl = saved.LoadFromString(text) ? saved.GetRoot().GetPugiNode() : pugi::xml_node{};
            const pugi::xml_node sceneEl = FindSceneElement(rootEl, scene.GetName().ToStringView());
            if (!sceneEl) {
                ContentFinding finding;
                finding.kind = ContentFindingKind::RoundTrip;
                finding.message = saved.GetRefusal().empty() ? String("the text a save writes does not load as a file that holds the scene")
                                                             : Format("the text a save writes would not load: {}", saved.GetRefusal());
                findings.Add(eastl::move(finding));
                return;
            }
            const NodeFileLoader loader = MakeFileSystemNodeLoader(files);
            // What the save keeps because it did not load is no part of the live scene, and `Dropped` names it already
            HeldReferences kept;
            kept.TakeOut(sceneEl, scene.GetUnloadedReferences());
            CheckSceneRoundTrip(scene, sceneEl, loader, ConfigManager::GetDiagnostics(), reported, findings);
            if (cook) {
                for (SceneCookFinding& found : CookSceneElement(rootEl, sceneEl, loader, kSceneConfigName)) {
                    ContentFinding finding;
                    finding.node = eastl::move(found.node);
                    finding.kind = ContentFindingKind::Cook;
                    finding.message = eastl::move(found.message);
                    findings.Add(eastl::move(finding));
                }
            }
        }

        /// A save of @p scene into a copy of @p configRoot: the notes it would write, and the check of what it writes
        void CheckSave(Scene& scene, pugi::xml_node configRoot, const FileSystem& files, bool cook, const Vector<SceneReadError>& reported, ContentFindings& findings) {
            XmlDocument copy;
            copy.LoadFromNode(configRoot);
            const NodeFileLoader loader = MakeFileSystemNodeLoader(files);
            Vector<SceneWriteNote> notes;
            const bool written = WriteSceneToConfig(copy.GetRoot().GetPugiNode(), scene, &loader, nullptr, &notes, "Content check");
            // SaveSceneToConfig refuses it ahead of the writer
            if (scene.IsCutByLimit()) {
                notes.push_back({SceneWriteNoteKind::Refused, nullptr, String("the scene was built without what a size or nesting limit cuts")});
            }
            for (SceneWriteNote& note : notes) {
                if (note.kind == SceneWriteNoteKind::KeptReference) {
                    continue;
                }
                const bool refused = note.kind == SceneWriteNoteKind::Refused;
                const ContentSeverity severity = refused || note.kind == SceneWriteNoteKind::NotSaved ? ContentSeverity::Error : ContentSeverity::Warning;
                ContentFinding finding;
                if (note.node != nullptr) {
                    finding = AtNode(PlaceOfLive(*note.node), ContentFindingKind::SaveNote, severity);
                } else {
                    finding.kind = ContentFindingKind::SaveNote;
                    finding.severity = severity;
                }
                finding.message = refused ? Format("the scene is not saved: {}", note.text) : eastl::move(note.text);
                findings.Add(eastl::move(finding));
            }
            // A refused write leaves the copy as the file is, which is nothing a save would write
            if (written) {
                CheckSavedText(scene, StringView(copy.ToText()), files, cook, reported, findings);
            }
        }

        /// The checks of @p scene against its file
        void CheckSceneFile(Scene& scene, const ConfigManager& configs, bool cook, ContentFindings& findings) {
            XmlNode root = configs.GetConfig(ConfigNames::scene);
            if (configs.IsBinaryConfig(ConfigNames::scene) || !root) {
                findings.AddUnchecked("there is no SceneConfig in XML (a cooked one is read only): neither what it holds nor what a save keeps was checked");
                return;
            }
            const pugi::xml_node rootEl = root.GetPugiNode();
            if (const auto version = CheckContentVersion(rootEl, kSceneConfigName); !version) {
                ContentFinding finding;
                finding.kind = ContentFindingKind::Read;
                finding.message = version.error();
                findings.Add(eastl::move(finding));
                return;
            }
            Vector<SceneReadError> reported;
            if (const pugi::xml_node sceneEl = FindSceneElement(rootEl, scene.GetName().ToStringView())) {
                reported = CheckSceneElement(sceneEl, scene, configs.GetFileSystem(), findings);
            }
            CheckSave(scene, rootEl, configs.GetFileSystem(), cook, reported, findings);
        }

        /// The context a canvas of @p scene is measured in, whatever the window: a Screen canvas at its reference size, a SceneView or World one at the scene's default view (the reference
        /// size when there is none), at density and scales 1 with no safe area
        UILayoutContext MakeTargetContext(const Scene& scene, const SceneNode& node, const UICanvasComponent& canvas) {
            const UICanvasScaleParams defaults;
            const bool hasReference = canvas._referenceWidth > 0.0f && canvas._referenceHeight > 0.0f;
            const Vec2 reference = hasReference ? Vec2{canvas._referenceWidth, canvas._referenceHeight} : Vec2{defaults.referenceWidth, defaults.referenceHeight};
            const Vec2 view = scene.GetDefaultViewSize();
            const bool hasView = view.x > 0.0f && view.y > 0.0f;
            const Vec2 output = canvas._space != CanvasSpace::Screen && hasView ? view : reference;

            UILayoutContext context;
            context.outputWidth = output.x;
            context.outputHeight = output.y;
            if (hasView) {
                context.sceneViewWidth = view.x;
                context.sceneViewHeight = view.y;
            }
            if (canvas._space == CanvasSpace::World) {
                if (const Optional<NodeBox> box = FindNodeBox(node)) {
                    context.worldBox = box->GetUprightRect();
                }
            }
            return context;
        }

        /// The walk of the authored nodes of a live scene, or of a node tree that is in no scene
        class NodeCheck {
        public:
            /// @p scene holds the nodes; null for a tree that is in none, whose canvases are not laid out
            NodeCheck(const Scene* scene, const ContentCheckSources& sources, ContentFindings& findings) : _scene(scene), _sources(sources), _findings(findings) {
                if (sources.references.files != nullptr) {
                    _loader = MakeFileSystemNodeLoader(*sources.references.files);
                }
            }

            void CheckNode(const SceneNode& node, const NodePlace& place) {
                CheckNodeFile(node, place);
                for (const auto& component : node.GetComponents()) {
                    CheckComponent(node, place, *component);
                    CheckPlacing(node, place, *component);
                }
                if (const auto canvas = node.GetComponent<UICanvasComponent>()) {
                    CheckScreen(place, *canvas);
                    CheckLayout(node, place, *canvas);
                }
            }

            /// The authored nodes below @p parent, whose path is @p parentPath, and so on down
            void CheckChildren(const SceneNode& parent, const String& parentPath) {
                for (const auto& child : parent.GetChildren()) {
                    if (child->IsGenerated()) {
                        continue;
                    }
                    NodePlace place{parentPath, _scene != nullptr ? child->GetRuntimeId() : 0};
                    if (!place.path.empty()) {
                        place.path += '/';
                    }
                    AppendSceneNodeSegment(place.path, parent, *child);
                    CheckNode(*child, place);
                    CheckChildren(*child, place.path);
                }
            }

            /// The node and component references of @p top and below it, hard and soft, and the ids written twice; @p unresolved is the weight of a reference
            /// that names nothing
            void CheckReferences(SceneNode& top, ContentSeverity unresolved) {
                Vector<ReferenceProblem> problems;
                FindReferenceProblems(top, ReferenceCheck::Content, problems);
                for (ReferenceProblem& problem : problems) {
                    if (IsNotSaved(problem)) {
                        continue;
                    }
                    ContentFinding finding;
                    finding.node = eastl::move(problem.nodePath);
                    finding.id = _scene != nullptr ? problem.node->GetRuntimeId() : 0;
                    finding.component = String(problem.component);
                    finding.field = eastl::move(problem.field);
                    finding.kind = ContentFindingKind::Reference;
                    finding.severity = problem.duplicateId ? ContentSeverity::Error : unresolved;
                    finding.message = eastl::move(problem.message);
                    if (problem.owner != nullptr) {
                        NameInstance(finding, *problem.node, *problem.owner);
                    }
                    _findings.Add(eastl::move(finding));
                }
            }

            /// Whether a canvas was left unchecked because it is in no scene
            [[nodiscard]] bool HasUnlaidCanvas() const {
                return _hasUnlaidCanvas;
            }

        private:
            /// Whether @p problem is about what no file holds: a generated node and all below it, or a field its component makes again
            static bool IsNotSaved(const ReferenceProblem& problem) {
                for (const SceneNode* node = problem.node; node != nullptr; node = node->GetParent()) {
                    if (node->IsGenerated()) {
                        return true;
                    }
                }
                if (problem.component.empty()) {
                    return false;
                }
                const auto component = problem.node->GetComponent(problem.component);
                return component && !component->IsFieldSaved(StringView(problem.field).substr(0, problem.field.find_first_of(".[")));
            }

            void CheckLayout(const SceneNode& node, const NodePlace& place, UICanvasComponent& canvas) {
                if (_scene == nullptr) {
                    _hasUnlaidCanvas = true;
                    return;
                }
                const UILayoutContext target = MakeTargetContext(*_scene, node, canvas);
                canvas.ProbeLayout(target, [&] { AddLayoutFindings(place, canvas, target); });
            }

            /// The findings of the layout @p canvas has, made for @p target, and of the screen with each of its named states on
            void AddLayoutFindings(const NodePlace& place, UICanvasComponent& canvas, const UILayoutContext& target) {
                const float scale = canvas.GetLayout().GetResolved().scale;
                const UILayoutValidatorOptions options = canvas.MakeValidatorOptions();
                for (const UILayoutIssue& issue : canvas.ValidateLayoutStates()) {
                    // A region is published by the game while it runs, so its absence says nothing for sure about the content
                    const ContentSeverity severity = issue.kind == UILayoutIssueKind::MissingRegion ? ContentSeverity::Warning : ContentSeverity::Error;
                    ContentFinding finding = AtComponent(place, canvas, issue.element.ToStringView(), ContentFindingKind::Layout, severity);
                    finding.message = Format("{} at x {}, y {}, size {} x {}", EnumUtils<UILayoutIssueKind>::ToString(issue.kind), issue.rect.x, issue.rect.y, issue.rect.w, issue.rect.h);
                    if (!issue.other.Empty()) {
                        finding.message += Format(", with '{}'", ShownClientText(issue.other.ToStringView()));
                    }
                    if (issue.kind == UILayoutIssueKind::TouchTargetTooSmall) {
                        const float shorterSide = UILayoutValidator::TouchTargetSize(issue.rect, scale, options.pixelDensity);
                        finding.message += Format(": the shorter side is {} window units, under minTouchSize {}", shorterSide, options.minTouchSize);
                    }
                    if (!issue.state.Empty()) {
                        finding.message += Format(", with the state '{}' on", ShownClientText(issue.state.ToStringView()));
                    }
                    finding.message += Format("; measured for a target of {} x {} at density {}", target.outputWidth, target.outputHeight, target.pixelDensity);
                    _findings.Add(eastl::move(finding));
                }
            }

            void CheckNodeFile(const SceneNode& node, const NodePlace& place) {
                const PoolString ref = node.GetSourceRef();
                if (ref.Empty() || !_loader) {
                    return;
                }
                pugi::xml_document file;
                String error;
                if (!_loader(ref.ToStringView(), file, error)) {
                    ContentFinding finding = AtNode(place, ContentFindingKind::Reference, ContentSeverity::Error);
                    finding.field = String(kSourceRefField);
                    finding.message = Format("the node file '{}' does not load: {}", ShownClientText(ref.ToStringView()), error);
                    _findings.Add(eastl::move(finding));
                }
            }

            void CheckComponent(const SceneNode& node, const NodePlace& place, IComponent& component) {
                FindBrokenReferences([&component](IPropertyVisitor& visitor) { component.AcceptPropertyVisitor(visitor); }, _sources.references,
                                     [&](StringView field, StringView message) {
                                         // What the component makes again when it is attached is no part of the file
                                         if (component.IsFieldSaved(field.substr(0, field.find_first_of(".[")))) {
                                             ContentFinding finding = AtComponent(place, component, field, ContentFindingKind::Reference, ContentSeverity::Error);
                                             finding.message = String(message);
                                             NameInstance(finding, node, component);
                                             _findings.Add(eastl::move(finding));
                                         }
                                     });
            }

            /// What the component itself says is wrong with where it stands
            void CheckPlacing(const SceneNode& node, const NodePlace& place, const IComponent& component) {
                ComponentProblems problems(_sources.references.files);
                component.ReportProblems(node, problems);
                for (const ComponentProblem& problem : problems.GetAll()) {
                    ContentFinding finding = AtComponent(place, component, StringView(problem.field), ContentFindingKind::Component, problem.severity);
                    finding.message = problem.message;
                    NameInstance(finding, node, component);
                    _findings.Add(eastl::move(finding));
                }
            }

            /// The file of a canvas's `source`, whose elements the canvas does not keep as a field. A missing one is a finding of the field already
            void CheckScreen(const NodePlace& place, const UICanvasComponent& canvas) {
                const StringView source = canvas._source.ToStringView();
                const FileSystem* const files = _sources.references.files;
                if (files == nullptr || !source.ends_with(kScreenExtension) || !ContentFileExists(*files, source)) {
                    return;
                }
                const auto add = [&](ContentFindingKind kind, StringView message) {
                    ContentFinding finding = AtComponent(place, canvas, kScreenSourceField, kind, ContentSeverity::Error);
                    finding.message = Format("{}: {}", ShownClientText(source), message);
                    _findings.Add(eastl::move(finding));
                };
                const Path file = files->ResolveContentPath(source);
                if (file.Empty()) {
                    return;  // a file is there, so the path is one outside the content: the field has that finding already
                }
                const Optional<String> text = XmlDocument::ReadFileBytes(file);
                if (!text) {
                    add(ContentFindingKind::Read, "the file cannot be read");
                    return;
                }
                FindScreenFaults(StringView(*text), _sources.references, [&add](ContentFindingKind kind, StringView field, StringView message) {
                    if (field.empty()) {
                        add(kind, message);
                    } else {
                        add(kind, Format("{}: {}", field, message));
                    }
                });
            }

            const Scene* _scene;
            const ContentCheckSources& _sources;
            ContentFindings& _findings;
            NodeFileLoader _loader;
            bool _hasUnlaidCanvas = false;
        };

        /// What the cook finds in @p text, the text of the node file of @p ref
        void CookNodeFileText(PoolString ref, StringView text, NodeFileLoaderRef loader, ContentFindings& findings) {
            XmlDocument document;
            Vector<String> messages;
            if (document.LoadFromString(text)) {
                BinarySerializer dropped;
                CookNodeDocument(ref.ToStringView(), document.GetRoot(), ref.ToStringView(), loader, dropped, messages);
            } else {
                messages.push_back("the text does not parse");
            }
            for (String& message : messages) {
                ContentFinding finding;
                finding.kind = ContentFindingKind::Cook;
                finding.message = eastl::move(message);
                findings.Add(eastl::move(finding));
            }
        }

    }  // namespace

    void ValidateSceneContent(Scene& scene, const ContentCheckSources& sources, ContentFindings& findings) {
        if (sources.configs != nullptr) {
            CheckSceneFile(scene, *sources.configs, sources.cook, findings);
        }
        NodeCheck check(&scene, sources, findings);
        check.CheckChildren(scene.GetRootNode(), {});
        check.CheckReferences(scene.GetRootNode(), ContentSeverity::Error);
    }

    void ValidateNodeFileContent(PoolString ref, StringView text, const ContentCheckSources& sources, ContentFindings& findings) {
        XmlDocument document;
        if (!document.LoadFromString(text)) {
            ContentFinding finding;
            finding.kind = ContentFindingKind::Read;
            finding.message = "the node file does not parse";
            findings.Add(eastl::move(finding));
            return;
        }
        const String what = Format("Content check: node file '{}'", ref.ToStringView());
        const FileSystem* const files = sources.references.files;
        const NodeFileLoader loader = files != nullptr ? MakeFileSystemNodeLoader(*files) : MakeFailingNodeLoader("there is no file system");
        const DetachedNode read = ReadNodeFileDetached(document.GetRoot().GetPugiNode(), ref.ToStringView(), loader, ConfigManager::GetDiagnostics(), StringView(what));
        // Without a file system a reference cannot be told from a broken one, so neither the nested nodes nor a cook of them say anything
        const bool unread = files == nullptr && !read.nestedErrors.empty();
        if (unread) {
            findings.AddUnchecked("there is no file system: the node files that this one nests were not read, and it was not cooked");
        } else {
            AddNestedFindings(findings, read, {}, "node file");
        }
        AddReadFindings(findings, {}, read.errors, ContentSeverity::Error);
        AddReadFindings(findings, {}, read.warnings, ContentSeverity::Warning);
        if (read.node) {
            read.node->LinkParents();
            NodeCheck check(nullptr, sources, findings);
            check.CheckNode(*read.node, {});
            check.CheckChildren(*read.node, {});
            // A scene that holds an instance may have what the file alone does not
            check.CheckReferences(*read.node, ContentSeverity::Warning);
            if (check.HasUnlaidCanvas()) {
                findings.AddUnchecked("a node file is in no scene, so its canvases were not laid out: validate a scene that holds an instance");
            }
        }
        if (sources.cook && !unread) {
            CookNodeFileText(ref, text, loader, findings);
        }
    }

}  // namespace BECore

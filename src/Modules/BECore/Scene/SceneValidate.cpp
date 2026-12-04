#include "SceneValidate.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/Widgets/ContentFindings.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kSourceRefField = "sourceRef";
        constexpr StringView kScreenSourceField = "source";
        constexpr StringView kScreenExtension = ".ui.xml";

        /// A finding at @p node, with no component and no field yet
        ContentFinding AtNode(const SceneNode& node, ContentFindingKind kind, ContentSeverity severity) {
            ContentFinding finding;
            AppendSceneNodePath(finding.node, node);
            finding.id = node.GetRuntimeId();
            finding.kind = kind;
            finding.severity = severity;
            return finding;
        }

        ContentFinding AtComponent(const SceneNode& node, const IComponent& component, StringView field, ContentFindingKind kind, ContentSeverity severity) {
            ContentFinding finding = AtNode(node, kind, severity);
            finding.component = String(component.GetTypeMeta().typeName.data());
            finding.field = String(field);
            return finding;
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

        /// What the `<scene>` @p sceneEl of the file holds that a load of it refuses, does not know or drops
        void CheckSceneElement(pugi::xml_node sceneEl, const Scene& scene, const FileSystem& files, ContentFindings& findings) {
            const DiagnosticsMode diagnostics = ConfigManager::GetDiagnostics();
            const DetachedSceneFields fields = ReadSceneFieldsDetached(sceneEl, diagnostics);
            AddReadFindings(findings, {}, fields.errors, ContentSeverity::Error);
            AddReadFindings(findings, {}, fields.warnings, ContentSeverity::Warning);

            const NodeFileLoader loader = MakeFileSystemNodeLoader(files);
            const String what = Format("Content check: scene '{}'", scene.GetName().CStr());
            Vector<PoolString> names;  // of the nodes read so far, for the index in the path of a namesake
            for (const DetachedNode& read : ReadSceneNodesDetached(sceneEl, loader, diagnostics, StringView(what))) {
                if (!read.node) {
                    ContentFinding finding;
                    finding.kind = ContentFindingKind::Dropped;
                    finding.message = Format("the node reference '{}' cannot be used, so the scene lacks the node and a save removes it: {}", ShownClientText(read.ref), read.expansionError);
                    findings.Add(eastl::move(finding));
                    continue;
                }
                String path;
                AppendSceneNodeSegment(path, *read.node);
                if (const auto earlier = eastl::count(names.begin(), names.end(), read.node->GetName()); earlier > 0) {
                    path += Format("[{}]", earlier);
                }
                names.push_back(read.node->GetName());
                AddReadFindings(findings, StringView(path), read.errors, ContentSeverity::Error);
                AddReadFindings(findings, StringView(path), read.warnings, ContentSeverity::Warning);
            }
        }

        /// The notes a save of @p scene into a copy of @p configRoot would write
        void CheckSave(Scene& scene, pugi::xml_node configRoot, const FileSystem& files, ContentFindings& findings) {
            pugi::xml_document copy;
            const NodeFileLoader loader = MakeFileSystemNodeLoader(files);
            Vector<SceneWriteNote> notes;
            WriteSceneToConfig(copy.append_copy(configRoot), scene, &loader, nullptr, &notes);
            for (SceneWriteNote& note : notes) {
                const ContentSeverity severity = note.kind == SceneWriteNoteKind::NotSaved ? ContentSeverity::Error : ContentSeverity::Warning;
                ContentFinding finding;
                if (note.node != nullptr) {
                    finding = AtNode(*note.node, ContentFindingKind::SaveNote, severity);
                } else {
                    finding.kind = ContentFindingKind::SaveNote;
                    finding.severity = severity;
                }
                finding.message = eastl::move(note.text);
                findings.Add(eastl::move(finding));
            }
        }

        /// The checks of @p scene against its file
        void CheckSceneFile(Scene& scene, const ConfigManager& configs, ContentFindings& findings) {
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
            if (const pugi::xml_node sceneEl = FindSceneElement(rootEl, scene.GetName().ToStringView())) {
                CheckSceneElement(sceneEl, scene, configs.GetFileSystem(), findings);
            }
            CheckSave(scene, rootEl, configs.GetFileSystem(), findings);
        }

        /// The walk of the authored nodes of a live scene
        class SceneCheck {
        public:
            SceneCheck(const Scene& scene, const SceneCheckSources& sources, ContentFindings& findings) : _scene(scene), _sources(sources), _findings(findings) {
                if (sources.references.files != nullptr) {
                    _loader = MakeFileSystemNodeLoader(*sources.references.files);
                }
            }

            void CheckChildren(const SceneNode& parent) {
                for (const auto& child : parent.GetChildren()) {
                    if (!child->IsGenerated()) {
                        CheckNode(*child);
                        CheckChildren(*child);
                    }
                }
            }

            /// Whether a canvas was left without a layout for want of an output size
            [[nodiscard]] bool HasUnsizedCanvas() const {
                return _hasUnsizedCanvas;
            }

        private:
            void CheckNode(const SceneNode& node) {
                CheckNodeFile(node);
                for (const auto& component : node.GetComponents()) {
                    CheckComponent(node, *component);
                }
                if (const auto canvas = node.GetComponent<UICanvasComponent>()) {
                    CheckScreen(node, *canvas);
                    CheckLayout(node, *canvas);
                }
            }

            /// The size of the canvas's last layout, else that of the scene's last draw, else the fallback
            [[nodiscard]] Optional<Vec2> OutputSizeOf(const UICanvasComponent& canvas) const {
                if (const UICanvasLayout& layout = canvas.GetLayout(); layout.HasLayout()) {
                    return Vec2{layout.GetContext().outputWidth, layout.GetContext().outputHeight};
                }
                const Vec2 drawn = _scene.GetDrawOutputSize();
                const Optional<Vec2> size = drawn.x > 0.0f && drawn.y > 0.0f ? Optional<Vec2>(drawn) : _sources.fallbackOutput;
                return size && size->x > 0.0f && size->y > 0.0f ? size : Optional<Vec2>();
            }

            void CheckLayout(const SceneNode& node, UICanvasComponent& canvas) {
                const Optional<Vec2> output = OutputSizeOf(canvas);
                if (!output) {
                    _hasUnsizedCanvas = true;
                    return;
                }
                // The edits made since the last frame count
                canvas.UpdateLayout(output->x, output->y);
                for (const UILayoutIssue& issue : canvas.ValidateLayout()) {
                    // A region is published by the game while it runs, so its absence says nothing for sure about the content
                    const ContentSeverity severity = issue.kind == UILayoutIssueKind::MissingRegion ? ContentSeverity::Warning : ContentSeverity::Error;
                    ContentFinding finding = AtComponent(node, canvas, issue.element.ToStringView(), ContentFindingKind::Layout, severity);
                    finding.message = Format("{} at x {}, y {}, size {} x {}", EnumUtils<UILayoutIssueKind>::ToString(issue.kind), issue.rect.x, issue.rect.y, issue.rect.w, issue.rect.h);
                    if (!issue.other.Empty()) {
                        finding.message += Format(", with '{}'", ShownClientText(issue.other.ToStringView()));
                    }
                    _findings.Add(eastl::move(finding));
                }
            }

            void CheckNodeFile(const SceneNode& node) {
                const PoolString ref = node.GetSourceRef();
                if (ref.Empty() || !_loader) {
                    return;
                }
                pugi::xml_document file;
                String error;
                if (!_loader(ref.ToStringView(), file, error)) {
                    ContentFinding finding = AtNode(node, ContentFindingKind::Reference, ContentSeverity::Error);
                    finding.field = String(kSourceRefField);
                    finding.message = Format("the node file '{}' does not load: {}", ShownClientText(ref.ToStringView()), error);
                    _findings.Add(eastl::move(finding));
                }
            }

            void CheckComponent(const SceneNode& node, IComponent& component) {
                FindBrokenReferences([&component](IPropertyVisitor& visitor) { component.AcceptPropertyVisitor(visitor); }, _sources.references,
                                     [&](StringView field, StringView message) {
                                         // What the component makes again when it is attached is no part of the file
                                         if (component.IsFieldSaved(field.substr(0, field.find_first_of(".[")))) {
                                             ContentFinding finding = AtComponent(node, component, field, ContentFindingKind::Reference, ContentSeverity::Error);
                                             finding.message = String(message);
                                             _findings.Add(eastl::move(finding));
                                         }
                                     });
            }

            /// The file of a canvas's `source`, whose elements the canvas does not keep as a field. A missing one is a finding of the field already
            void CheckScreen(const SceneNode& node, const UICanvasComponent& canvas) {
                const StringView source = canvas._source.ToStringView();
                const FileSystem* const files = _sources.references.files;
                if (files == nullptr || !source.ends_with(kScreenExtension) || !ContentFileExists(*files, source)) {
                    return;
                }
                const auto add = [&](ContentFindingKind kind, StringView message) {
                    ContentFinding finding = AtComponent(node, canvas, kScreenSourceField, kind, ContentSeverity::Error);
                    finding.message = Format("{}: {}", ShownClientText(source), message);
                    _findings.Add(eastl::move(finding));
                };
                const Optional<String> text = XmlDocument::ReadFileBytes(files->ResolvePath(source));
                if (!text) {
                    add(ContentFindingKind::Read, "the file cannot be read");
                    return;
                }
                UIScreenContent content;
                for (const String& error : ReadScreenText(StringView(*text), content)) {
                    add(ContentFindingKind::Read, StringView(error));
                }
                FindBrokenReferences([&content](IPropertyVisitor& visitor) { content.AcceptPropertyVisitor(visitor); }, _sources.references,
                                     [&](StringView field, StringView message) { add(ContentFindingKind::Reference, Format("{}: {}", field, message)); });
            }

            const Scene& _scene;
            const SceneCheckSources& _sources;
            ContentFindings& _findings;
            NodeFileLoader _loader;
            bool _hasUnsizedCanvas = false;
        };

    }  // namespace

    void ValidateSceneContent(Scene& scene, const SceneCheckSources& sources, ContentFindings& findings) {
        if (sources.configs != nullptr) {
            CheckSceneFile(scene, *sources.configs, findings);
        }
        SceneCheck check(scene, sources, findings);
        check.CheckChildren(scene.GetRootNode());
        if (check.HasUnsizedCanvas()) {
            findings.AddUnchecked("there is no output size: the layout of the canvases that were never laid out was not checked");
        }
    }

}  // namespace BECore

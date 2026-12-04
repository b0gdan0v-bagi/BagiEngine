#include "SceneValidate.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentReferences.h>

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

        class SceneCheck {
        public:
            SceneCheck(const ContentReferenceSources& sources, ContentFindings& findings) : _sources(sources), _findings(findings) {
                if (sources.files != nullptr) {
                    _loader = MakeFileSystemNodeLoader(*sources.files);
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

        private:
            void CheckNode(const SceneNode& node) {
                CheckNodeFile(node);
                for (const auto& component : node.GetComponents()) {
                    CheckComponent(node, *component);
                }
                if (const auto canvas = node.GetComponent<UICanvasComponent>()) {
                    CheckScreen(node, *canvas);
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
                FindBrokenReferences([&component](IPropertyVisitor& visitor) { component.AcceptPropertyVisitor(visitor); }, _sources,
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
                if (_sources.files == nullptr || !source.ends_with(kScreenExtension) || !ContentFileExists(*_sources.files, source)) {
                    return;
                }
                const auto add = [&](ContentFindingKind kind, StringView message) {
                    ContentFinding finding = AtComponent(node, canvas, kScreenSourceField, kind, ContentSeverity::Error);
                    finding.message = Format("{}: {}", ShownClientText(source), message);
                    _findings.Add(eastl::move(finding));
                };
                const Optional<String> text = XmlDocument::ReadFileBytes(_sources.files->ResolvePath(source));
                if (!text) {
                    add(ContentFindingKind::Read, "the file cannot be read");
                    return;
                }
                UIScreenContent content;
                for (const String& error : ReadScreenText(StringView(*text), content)) {
                    add(ContentFindingKind::Read, StringView(error));
                }
                FindBrokenReferences([&content](IPropertyVisitor& visitor) { content.AcceptPropertyVisitor(visitor); }, _sources,
                                     [&](StringView field, StringView message) { add(ContentFindingKind::Reference, Format("{}: {}", field, message)); });
            }

            const ContentReferenceSources& _sources;
            ContentFindings& _findings;
            NodeFileLoader _loader;
        };

    }  // namespace

    void ValidateSceneContent(Scene& scene, const ContentReferenceSources& sources, ContentFindings& findings) {
        SceneCheck(sources, findings).CheckChildren(scene.GetRootNode());
    }

}  // namespace BECore

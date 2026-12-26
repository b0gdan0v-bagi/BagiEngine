#include "ProjectManifestShape.h"

#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Widgets/XmlShapeTree.h>

namespace BECore {

    const XmlShape& GetProjectManifestShape() {
        static const XmlShape shape{.attributes = {{.name = kProjectNameAttribute, .required = true},
                                                   {.name = kProjectStartSceneAttribute, .required = true},
                                                   {.name = kProjectDescriptionAttribute},
                                                   {.name = kEngineVersionAttribute, .readOnly = true},
                                                   {.name = kContentVersionAttribute, .kind = XmlAttributeKind::Unsigned, .readOnly = true}}};
        return shape;
    }

    Vector<String> CheckProjectManifest(const XmlShapeElement& root) {
        Vector<String> problems;
        for (const StringView name : {kProjectNameAttribute, kProjectStartSceneAttribute}) {
            const String* value = root.FindAttribute(name);
            if (value == nullptr || value->empty()) {
                problems.push_back(Format("{}: the manifest needs it, not empty", name));
            }
        }
        return problems;
    }

    void AddProjectManifestShape(XmlShapeRegistry& registry) {
        if (registry.FindByFile(kProjectManifestFile) == nullptr) {
            registry.Register({.stem = {},
                               .projectFile = kProjectManifestFile,
                               .rootElement = kProjectManifestElement,
                               .shape = &GetProjectManifestShape(),
                               .check = CheckProjectManifest,
                               .noNewReason = "a project has its manifest from the start: editor_command 'project.new' makes a new project"});
        }
    }

}  // namespace BECore

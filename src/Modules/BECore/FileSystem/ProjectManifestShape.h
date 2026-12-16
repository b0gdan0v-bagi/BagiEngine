#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/XmlShape.h>

namespace BECore {

    /// The shape of `project.xml`: `name`, `startScene` and `description`, and the versions a save of the project stamps, which a client reads and cannot write
    [[nodiscard]] const XmlShape& GetProjectManifestShape();

    /// What `ReadProjectManifest` refuses in @p root, as "where: what": a `name` or `startScene` that is missing or empty
    [[nodiscard]] Vector<String> CheckProjectManifest(const XmlShapeElement& root);

    /// Adds the shape of the manifest to @p registry unless the file has an entry already; called by `XmlShapeDocumentSource`
    void AddProjectManifestShape(XmlShapeRegistry& registry);

}  // namespace BECore

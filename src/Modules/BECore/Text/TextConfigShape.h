#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/XmlShape.h>

namespace BECore {

    /// The shape of `config/TextConfig.xml`: the attributes `TextSettings::FromConfig` reads, the families with their faces and the preload ranges
    [[nodiscard]] const XmlShape& GetTextConfigShape();

    /**
     * @brief What `TextSettings::FromConfig` would skip, cut or clamp in @p root, as "where: what"
     *
     * A family needs a unique name and a face, a face a weight of `TextSettingsLimits` and a path, a range `from <= to <= Utf8::kMaxCodePoint`, `pageSize`
     * the span the reader clamps it to. The reader only warns; a document does not save what it would not read as written.
     */
    [[nodiscard]] Vector<String> CheckTextConfig(const XmlShapeElement& root);

    /// Adds the shape of `TextConfig` to @p registry unless the file has an entry already (a game's own wins); called by `XmlShapeDocumentSource`
    void AddTextConfigShape(XmlShapeRegistry& registry);

}  // namespace BECore

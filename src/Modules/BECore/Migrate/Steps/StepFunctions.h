#pragma once

#include <BECore/Types/Types.h>

/// The functions of the engine's steps, one source file each, where its comment says what it rewrites and refuses. EngineSteps.cpp lists them
namespace BECore::Migrate {

    class MigrationContext;
    class XmlTextDocument;

    /// `S0001UIButtonToComponents.cpp`
    void MigrateUIButtons(XmlTextDocument& document, MigrationContext& context);
    /// `S0002UIGroupChildrenToComponents.cpp`
    void MigrateUIGroupChildren(XmlTextDocument& document, MigrationContext& context);
    /// `S0003UIToggleSliderToComponents.cpp`
    void MigrateUITogglesAndSliders(XmlTextDocument& document, MigrationContext& context);
    /// `S0004UITextImageDropdownToComponents.cpp`
    void MigrateUITextsAndImages(XmlTextDocument& document, MigrationContext& context);
    /// `S0005ComponentEnabled.cpp`
    void MigrateComponentEnabled(XmlTextDocument& document, MigrationContext& context);
    /// `S0006Transform3D.cpp`
    void MigrateTransform3D(XmlTextDocument& document, MigrationContext& context);
    /// `S0007NodeOverridePatches.cpp`
    void MigrateNodeOverridePatches(XmlTextDocument& document, MigrationContext& context);
    /// `S0008AppNames.cpp`
    void MigrateAppNames(XmlTextDocument& document, MigrationContext& context);
    /// `S0008AppNames.cpp`: the documents the step rewrites
    void MigrateAppNameDocuments(XmlTextDocument& document, StringView fileName, MigrationContext& context);

}  // namespace BECore::Migrate

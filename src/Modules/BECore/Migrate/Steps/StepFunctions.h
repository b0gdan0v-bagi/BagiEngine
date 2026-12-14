#pragma once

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

}  // namespace BECore::Migrate

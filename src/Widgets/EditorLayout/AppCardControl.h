#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore {

    class AppEditorTools;
    class ConfigManager;
    class ControlService;
    class FileSystem;

    /// The bounds of an `app_card` answer: what is left out of any of them is said by `truncated`
    inline constexpr size_t kMaxCardKinds = 16;
    inline constexpr size_t kMaxCardNames = 20;
    inline constexpr size_t kMaxCardPanels = 32;
    inline constexpr size_t kMaxCardTextBytes = 80;

    // The texts of an answer are views into the documents, the catalogue and the locals of the handler while it is written

    struct AppCardDocumentAnswer {
        BE_CLASS(AppCardDocumentAnswer)

        BE_REFLECT_FIELD TextView kind;
        BE_REFLECT_FIELD TextView title;
        BE_REFLECT_FIELD ArenaVector<TextView> names;
        /// Every name there is, also those `names` leaves out
        BE_REFLECT_FIELD uint64_t total = 0;
        /// The name of the open document, when it is of this kind
        BE_REFLECT_FIELD Optional<TextView> current;
        /// The config names of the panel assets that open with a document of the kind
        BE_REFLECT_FIELD ArenaVector<TextView> panels;
    };

    struct AppCardPanelAnswer {
        BE_CLASS(AppCardPanelAnswer)

        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD TextView title;
        /// The row that opens it
        BE_REFLECT_FIELD Optional<TextView> command;
    };

    /// `app_card`
    struct AppCardAnswer {
        BE_CLASS(AppCardAnswer)

        BE_REFLECT_FIELD ArenaVector<AppCardDocumentAnswer> documents;
        BE_REFLECT_FIELD ArenaVector<AppCardPanelAnswer> panels;
        /// Present (true) when a bound cut a list
        BE_REFLECT_FIELD Optional<bool> truncated;
        /// Present (true) when the project has notes; nothing of their text is answered
        BE_REFLECT_FIELD Optional<bool> notes;
    };

    /// The editor tools of the active app, or null
    using AppCardToolsProvider = MoveOnlyFunction<const AppEditorTools*()>;

    /**
     * @brief Registers `app_card` on @p service: the documents and the panels the program adds to the editor (`.claude/rules/control-editor-api.md`)
     *
     * A panel is the program's when its asset file lies in the `config` folder of a content root above the engine's, which is the first of
     * `FileSystem::GetContentRoots`, or when the active app declares it as a debug panel. @p configs and @p fileSystem must outlive the registration.
     */
    void RegisterAppCardControl(ControlService& service, const ConfigManager& configs, const FileSystem& fileSystem, AppCardToolsProvider tools);

    void UnregisterAppCardControl(ControlService& service);

}  // namespace BECore

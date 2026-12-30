#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    /// What the Save button of the main toolbar shows
    struct SaveAllView {
        BE_CLASS(SaveAllView)

        BE_REFLECT_FIELD String label = "Saved";  // "Save" with the number of files past one
        BE_REFLECT_FIELD String tooltip = "All saved";
        BE_REFLECT_FIELD bool canSave = false;
    };

    /**
     * @brief The model of the toolbar's Save button: what `file.saveAll` would write, by name, and what it would leave
     *
     * The list of the documents allocates, so it is read a few frames after something that may have made or saved an edit (an editor command, a released click,
     * Enter or Tab, a step of the scene history, a call of a control client, a Play or an attach) and on no other frame.
     */
    class SaveAllModel : public IPanelModel {
        BE_CLASS(SaveAllModel)
    public:
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const SaveAllView& GetView() const {
            return _view;
        }

    private:
        /// What moves without a command or a click of this editor
        struct Causes {
            uint64_t historyVersion = 0;
            uint64_t clientCalls = 0;
            bool historyDirty = false;
            bool playing = false;
            bool attached = false;

            bool operator==(const Causes&) const = default;
        };

        // The frames from a cause to the read: every subscriber of its command has then run, and the panels have taken what was typed
        static constexpr uint32_t kReadDelay = 3;

        void NoteCause();
        void Read();

        SaveAllView _view;
        Causes _causes;
        uint32_t _wait = 0;
        bool _again = false;  // a cause came while a read was waiting
        bool _everRead = false;
    };

    /// What `file.saveAll` does: `EditorDocuments::SaveAll`, then a toast that names what dropped its edits and one that names what stayed unsaved
    void SaveAllDocuments(EditorDocuments& documents);

}  // namespace BECore

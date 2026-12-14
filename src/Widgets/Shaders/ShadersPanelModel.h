#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    class FileSystem;
    class ShaderLibrary;

    /// One error of a shader that did not build, as text
    struct ShaderProblemRow {
        BE_CLASS(ShaderProblemRow)

        BE_REFLECT_FIELD String shader;
        /// The file's name and line, short enough for a cell; `location` with the whole path
        BE_REFLECT_FIELD String place;
        /// The argument of `shaders.open`
        BE_REFLECT_FIELD String location;
        /// Broken into lines, since a table cell does not wrap
        BE_REFLECT_FIELD String message;
        /// False for an error that names no shader file
        BE_REFLECT_FIELD bool canOpen = false;

        /// As `ShaderDiagnostic` names them
        String file;
        uint32_t line = 0;
    };

    /// What `ShadersPanel.xml` binds to
    struct ShadersPanelView {
        BE_CLASS(ShadersPanelView)

        BE_REFLECT_FIELD bool hasProblems = false;
        BE_REFLECT_FIELD Vector<ShaderProblemRow> problems;
    };

    /**
     * @brief The model of the Shaders panel asset: the problems of the `ShaderLibrary` as rows, a row per error
     *
     * Command: `shaders.open` (the argument is the `location` of a row) opens the file at the line with the preference `externalEditor`. The rows are
     * made again only when `ShaderLibrary::GetProblemsRevision()` moved, so a steady frame allocates nothing.
     */
    class ShadersPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(ShadersPanelModel)
    public:
        /// The signature of `LaunchEditor`
        using Launcher = MoveOnlyFunction<bool(StringView, const char*, uint32_t, String&)>;

        ShadersPanelModel() = default;

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The library whose problems are shown and the files its paths name; those of `CoreManager` unless a test sets others. Both must outlive the model
        void SetSources(const ShaderLibrary& library, const FileSystem& files);

        /// Replaces `LaunchEditor`, so that a test starts no process
        void SetLauncher(Launcher launcher);

        [[nodiscard]] const ShadersPanelView& GetView() const {
            return _view;
        }

    private:
        [[nodiscard]] const ShaderLibrary& Library() const;
        [[nodiscard]] const FileSystem& Files() const;
        void RebuildView();
        void Open(const ShaderProblemRow& row);
        void OnPreferencesChanged(const EditorPreferencesChangedEvent& event);

        ShadersPanelView _view;
        const ShaderLibrary* _library = nullptr;
        const FileSystem* _files = nullptr;
        Launcher _launcher;
        String _externalEditor;
        Optional<uint64_t> _builtRevision;
    };

}  // namespace BECore

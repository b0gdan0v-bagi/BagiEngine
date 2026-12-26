#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class IComponent;

    /**
     * @brief What every bindings document can call with no code of a game: the object of a level of the type `BindingUi` (`Bindings/CLAUDE.md`, "The `ui` object")
     *
     * It works on the scene of the component that runs the document, and without a scene its calls on one do nothing. A name that finds nothing is warned about once.
     */
    class BindingUi {
        BE_CLASS(BindingUi)
    public:
        BindingUi() = default;
        /// @p owner outlives this object
        explicit BindingUi(const IComponent& owner) : _owner(&owner) {}

        /// For a document that runs from now on: its messages name @p documentName, and what was warned about is forgotten
        void Reset(StringView documentName);

        /// Takes what the services say now into the fields below, which a formula reads; the host calls it each time it hands this object out
        void Refresh();

        /// Shows or hides every canvas on a node of the name @p node
        BE_FUNCTION void SetCanvasVisible(PoolString node, bool visible);

        /// Shows or hides, in every canvas, its first element of the name @p element (`UICanvasComponent::SetElementVisible`)
        BE_FUNCTION void SetElementVisible(PoolString element, bool visible);

        /// Turns the named state @p state on or off, in every canvas, for its first element of the name @p element (`UICanvasComponent::SetElementState`)
        BE_FUNCTION void SetElementState(PoolString element, PoolString state, bool on);

        /// Sets a variable that UI text is bound to (`UIVars`)
        BE_FUNCTION void SetVar(PoolString name, PoolString value);
        BE_FUNCTION void SetVarBool(PoolString name, bool value);
        BE_FUNCTION void SetVarInt(PoolString name, int32_t value);
        BE_FUNCTION void SetVarFloat(PoolString name, float value);

        /// The levels of the mixer (`master`, `sfx`, `music`, `ui`) and the UI theme, taken as text because a control sends text. A name or a value that does not
        /// read is warned about once and changes nothing
        BE_FUNCTION void SetVolume(PoolString bus, PoolString level);
        BE_FUNCTION void SetMuted(PoolString bus, PoolString muted);
        BE_FUNCTION void SetTheme(PoolString theme);

        /// The windows and pop-ups of `UIWindows`. A handler of their events may destroy the owner, so nothing of this object is read afterwards
        BE_FUNCTION void OpenWindow(PoolString window);
        BE_FUNCTION void CloseWindow(PoolString window);
        BE_FUNCTION void QueueWindow(PoolString window, PoolString value);
        BE_FUNCTION void ClearWindows();

        /// Takes the Back whose `InputEvents::BackEvent` is being delivered (`AppLifecycle::TakeBack`), so that the app does not quit under it
        BE_FUNCTION void TakeBack();

        /// Emits `InputEvents::ActionEvent`, as a widget does. A handler of it may destroy the owner, so nothing of this object is read afterwards
        BE_FUNCTION void Act(PoolString action, PoolString value);

    private:
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) PoolString _theme;  ///< empty in an app with no themes
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) float _masterVolume = 0.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) float _sfxVolume = 0.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) float _musicVolume = 0.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) float _uiVolume = 0.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) bool _masterMuted = false;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) bool _sfxMuted = false;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) bool _musicMuted = false;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) bool _uiMuted = false;

        const IComponent* _owner = nullptr;
        String _documentName;
        HashSet<PoolString> _missingCanvases;
        HashSet<PoolString> _missingElements;
        HashSet<PoolString> _unknownLevels;
        HashSet<PoolString> _badValues;
        HashSet<PoolString> _unknownThemes;
    };

}  // namespace BECore

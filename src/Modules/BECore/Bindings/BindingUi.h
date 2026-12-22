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

        /// Shows or hides every canvas on a node of the name @p node
        BE_FUNCTION void SetCanvasVisible(PoolString node, bool visible);

        /// Shows or hides, in every canvas, its first element of the name @p element (`UICanvasComponent::SetElementVisible`)
        BE_FUNCTION void SetElementVisible(PoolString element, bool visible);

        /// Sets a variable that UI text is bound to (`UIVars`)
        BE_FUNCTION void SetVar(PoolString name, PoolString value);
        BE_FUNCTION void SetVarBool(PoolString name, bool value);
        BE_FUNCTION void SetVarInt(PoolString name, int32_t value);

        /// The windows and pop-ups of `UIWindows`. A handler of their events may destroy the owner, so nothing of this object is read afterwards
        BE_FUNCTION void OpenWindow(PoolString window);
        BE_FUNCTION void CloseWindow(PoolString window);
        BE_FUNCTION void QueueWindow(PoolString window, PoolString value);
        BE_FUNCTION void ClearWindows();

        /// Emits `InputEvents::ActionEvent`, as a widget does. A handler of it may destroy the owner, so nothing of this object is read afterwards
        BE_FUNCTION void Act(PoolString action, PoolString value);

    private:
        const IComponent* _owner = nullptr;
        String _documentName;
        HashSet<PoolString> _missingCanvases;
        HashSet<PoolString> _missingElements;
    };

}  // namespace BECore

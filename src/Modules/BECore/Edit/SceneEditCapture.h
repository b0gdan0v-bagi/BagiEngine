#pragma once

#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief An edit of some components that is open between SceneEditHistory::BeginEdit and CommitEdit
     *
     * Kept by whoever edits and begun again and again: beginning it on the components it already holds, unchanged, allocates nothing, so it may be begun
     * every frame. An edit that is not committed is dropped. It holds its components, and the elements of a canvas, until it is begun again or released.
     * One user per object: edits that are open at the same time (a drag, the inspector's) each have their own.
     */
    class SceneEditCapture {
    public:
        /// Ends the edit without a step and lets go of what was held. A node id SceneEditHistory::MakeReference() gave stays on its node
        void Release() {
            _targets.clear();
            _ids.clear();
            _scene = 0;
        }

        /// Between SceneEditHistory::Capture() and the end of the edit
        [[nodiscard]] bool IsOpen() const {
            return _scene != 0;
        }

    private:
        friend class SceneEditHistory;

        struct Target {
            IntrusivePtr<IComponent> component;
            ComponentEditState state;
            /// The values a draw had written into `state`
            DrawnNotes drawn;
            /// What the editor began from, kept from the first SceneEditHistory::RebaseEdit(), which makes `state` newer than that
            Optional<ComponentEditState> begun;
            /// The values a draw had written into `begun`
            DrawnNotes begunDrawn;
            /// What SuspendEdit() took back, for RebaseEdit() to make again; null for nothing
            UniquePtr<ComponentEditCommand> suspended;
        };

        /// A node id given while the edit was open (SceneEditHistory::MakeReference)
        struct GivenId {
            uint64_t node = 0;
            PoolString id;
            bool isInstanceId = false;
        };

        Vector<Target> _targets;
        Vector<GivenId> _ids;
        uint64_t _scene = 0;     // the runtime id of the root of the scene of the open edit; 0 while none is open
        size_t _stepNumber = 0;  // CommandHistory::GetStepNumber() when `state` was taken: the steps from there on are newer than it
        size_t _groupSize = 0;   // the commands the open group held then: those past them are newer too
    };

}  // namespace BECore

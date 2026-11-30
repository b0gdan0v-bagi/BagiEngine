#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * @brief A document with a history of its own that `edit.undo`, `edit.redo` and the lists of steps can act on
     *
     * A target that dies gives the focus back, so the registry never keeps one that is gone. Main thread only.
     */
    class IUndoTarget {
    public:
        IUndoTarget() = default;
        IUndoTarget(const IUndoTarget&) = delete;
        IUndoTarget& operator=(const IUndoTarget&) = delete;
        virtual ~IUndoTarget();

        /// The steps of the document
        [[nodiscard]] virtual const CommandHistory& GetHistory() const = 0;

        /// False while the document must not be edited: the history is still shown
        [[nodiscard]] virtual bool TakesSteps() const = 0;

        /// Undoes or redoes up to @p position of the history; `NothingToDo` while it takes no steps
        virtual EditResult JumpTo(size_t position) = 0;

        /// What a list of the steps calls the document; empty when there is none. It lives until the document changes
        [[nodiscard]] virtual StringView GetDocumentName() const = 0;
    };

    /**
     * @brief Which document `edit.undo` and `edit.redo` step: one target at a time, so one chord never steps two histories
     *
     * The scene's target is built in (`CoreManager::GetSceneEditHistory()` over the active scene, no steps in remote mode) and answers unless another one
     * took the focus. Whoever runs one of the two commands asks here first. Asking allocates nothing.
     */
    class EditorUndoRegistry : public Singleton<EditorUndoRegistry> {
    public:
        EditorUndoRegistry();

        [[nodiscard]] IUndoTarget& GetTarget() const {
            return _focused != nullptr ? *_focused : *_scene;
        }

        [[nodiscard]] bool IsTarget(const IUndoTarget& target) const {
            return &GetTarget() == &target;
        }

        [[nodiscard]] bool IsSceneTarget() const {
            return IsTarget(*_scene);
        }

        /// @p target answers from now on
        void Focus(IUndoTarget& target);

        /// The scene's target answers from now on
        void FocusScene() {
            Focus(*_scene);
        }

        /// The scene's target answers again when @p target did; nothing otherwise
        void Release(const IUndoTarget& target);

        /// Moves with every change of the target, so a view of it is made again only then
        [[nodiscard]] uint64_t Revision() const {
            return _revision;
        }

    private:
        IUndoTarget* _focused = nullptr;  // null: the scene's
        uint64_t _revision = 1;
        UniquePtr<IUndoTarget> _scene;  // last: it releases itself when it dies, while the members above are alive
    };

    /// Notes the frame in which the focus arrives at an ImGui window; its child windows and the popups opened from it are part of it
    class FocusArrival {
    public:
        /// Between the window's `Begin` and `End`, once per frame: true in the first frame of a focus
        [[nodiscard]] bool Update();

        /// The window is closed: the focus it has next is a new one
        void Reset() {
            _hasFocus = false;
        }

    private:
        bool _hasFocus = false;
    };

}  // namespace BECore

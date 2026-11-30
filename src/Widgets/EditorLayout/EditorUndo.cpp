#include "EditorUndo.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <imgui.h>

namespace BECore {

    namespace {

        Scene* FindActiveScene() {
            SceneManager* const scenes = CoreManager::FindSceneManager();
            return scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        }

        class SceneUndoTarget final : public IUndoTarget {
        public:
            [[nodiscard]] const CommandHistory& GetHistory() const override {
                return CoreManager::GetSceneEditHistory().GetSteps();
            }

            [[nodiscard]] bool TakesSteps() const override {
                // The editor shows an attached program then, and nothing local may be edited
                return RemoteSessionRegistry::GetInstance().GetRemote() == nullptr;
            }

            EditResult JumpTo(size_t position) override {
                Scene* const scene = FindActiveScene();
                if (scene == nullptr || !TakesSteps()) {
                    return EditResult::NothingToDo;
                }
                // A step that no longer fits the scene is dropped by the history, which says so in the log
                return CoreManager::GetSceneEditHistory().JumpTo(*scene, position);
            }

            [[nodiscard]] StringView GetDocumentName() const override {
                const Scene* const scene = FindActiveScene();
                return scene != nullptr ? scene->GetName().ToStringView() : StringView{};
            }
        };

    }  // namespace

    IUndoTarget::~IUndoTarget() {
        // The registry may be gone already (a test destroys it)
        if (EditorUndoRegistry::IsInstanceCreated()) {
            EditorUndoRegistry::GetInstance().Release(*this);
        }
    }

    EditorUndoRegistry::EditorUndoRegistry() : _scene(MakeUnique<SceneUndoTarget>()) {}

    void EditorUndoRegistry::Focus(IUndoTarget& target) {
        IUndoTarget* const focused = &target == _scene.get() ? nullptr : &target;
        if (focused != _focused) {
            _focused = focused;
            ++_revision;
        }
    }

    void EditorUndoRegistry::Release(const IUndoTarget& target) {
        if (_focused == &target) {
            _focused = nullptr;
            ++_revision;
        }
    }

    bool FocusArrival::Update() {
        const bool hasFocus = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const bool arrived = hasFocus && !_hasFocus;
        _hasFocus = hasFocus;
        return arrived;
    }

}  // namespace BECore

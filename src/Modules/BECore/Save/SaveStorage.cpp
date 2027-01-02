#include "SaveStorage.h"

#ifdef __EMSCRIPTEN__
#include <BECore/Threading/BrowserMainThread.h>
#include <emscripten/em_asm.h>
#endif

namespace BECore {

    namespace {

        MoveOnlyFunction<void()>& Handler() {
            static MoveOnlyFunction<void()> handler;
            return handler;
        }

#ifdef __EMSCRIPTEN__
        void CheckOwner() {
            AssertBrowserMainThread("The save storage");
        }

        // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it (it splits === into == =)
        // clang-format off
        bool PageSavesArePersistent() {
            return EM_ASM_INT({
                var saves = Module.bagiSaves;
                return saves && saves.state === 'persistent' ? 1 : 0;
            }) != 0;
        }

        bool PageSavesAreHeldElsewhere() {
            return EM_ASM_INT({
                var saves = Module.bagiSaves;
                return saves && saves.heldByAnotherTab ? 1 : 0;
            }) != 0;
        }

        bool PageLoadedProjectPack() {
            return EM_ASM_INT({
                return Module.bagiProjectPack ? 1 : 0;
            }) != 0;
        }

        void MarkPageDirty() {
            EM_ASM({
                var saves = Module.bagiSaves;
                if (saves && typeof saves.markDirty === 'function') {
                    saves.markDirty();
                }
            });
        }
        // clang-format on
#endif

    }  // namespace

    Path PersistentSaveDirectory() {
#ifdef __EMSCRIPTEN__
        return Path(kWebSaveDirectory);
#else
        return {};
#endif
    }

    SaveStorageState GetSaveStorageState() {
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return PageSavesArePersistent() ? SaveStorageState::Persistent : SaveStorageState::NotRemembered;
#else
        return SaveStorageState::NotApplicable;
#endif
    }

    bool IsSaveStorageHeldByAnotherTab() {
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return PageSavesAreHeldElsewhere();
#else
        return false;
#endif
    }

    bool IsProjectFromPagePack() {
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return PageLoadedProjectPack();
#else
        return false;
#endif
    }

    void NotifySaveChanged() {
        if (const auto& handler = Handler()) {
            handler();
            return;
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        MarkPageDirty();
#endif
    }

    void SetSaveChangedHandler(MoveOnlyFunction<void()> handler) {
        Handler() = std::move(handler);
    }

}  // namespace BECore

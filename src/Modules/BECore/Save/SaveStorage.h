#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore {

    /// The save folder of a browser build: a folder of the page's virtual file system that the page keeps in the site's IndexedDB (web/saves.js)
    inline constexpr StringView kWebSaveDirectory = "/bagi/saves";

    /**
     * @brief Whether the files of the save folder outlive the program.
     *
     * NotApplicable: the platform keeps the folder itself (a desktop build); nothing to ask. Persistent: a browser build whose
     * page mounted the folder on IndexedDB. NotRemembered: a browser build whose saves live in memory only and are gone at the
     * next reload (IndexedDB refused or did not answer in time, another tab of the page writes the folder, or the page has no
     * web/saves.js).
     */
    CORE_ENUM(SaveStorageState, uint8_t, NotApplicable, Persistent, NotRemembered)

    /**
     * @brief The folder a game passes to SaveGameService::Initialize() to get saves that survive a reload
     *
     * kWebSaveDirectory in a browser build, an empty path elsewhere (the game keeps its own real folder there).
     */
    [[nodiscard]] Path PersistentSaveDirectory();

    /**
     * @brief Whether the saves are remembered. Read after the game started: the page settles it before the start.
     *
     * A browser build asks the page (Module.bagiSaves.state); a page without it reads as NotRemembered. Main thread only.
     */
    [[nodiscard]] SaveStorageState GetSaveStorageState();

    /**
     * @brief Whether another tab of the page writes the save folder, so that this one never does.
     *
     * GetSaveStorageState() then answers NotRemembered, and the files are those stored when this tab started. It can turn true
     * after the start: a page restored from the back/forward cache may have lost the folder. False in a page without
     * web/saves.js and outside a browser build. Main thread only.
     */
    [[nodiscard]] bool IsSaveStorageHeldByAnotherTab();

    /// Whether the project of the page came as a pack beside it (web/project_pack.js). False outside a browser build. Main thread only.
    [[nodiscard]] bool IsProjectFromPagePack();

    /**
     * @brief Tell the storage that a save file was written or removed, so it can flush it
     *
     * SaveGameService calls it after a successful WriteSlot() and Delete(). In a browser build the default handler asks the
     * page to flush the folder to IndexedDB soon; elsewhere it does nothing. Main thread only.
     */
    void NotifySaveChanged();

    /// For tests: replace what NotifySaveChanged() calls. An empty function restores the default.
    void SetSaveChangedHandler(MoveOnlyFunction<void()> handler);

}  // namespace BECore

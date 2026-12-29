#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class Scene;
    class SceneManager;
    class SceneStateSnapshot;

    /**
     * @brief Whether @p text can name a new scene of @p scenes; the interned name, or the sentence a person and an agent read
     *
     * Refused: an empty text, a control character, a space at either end, more than ReaderLimits::kMaxPoolStringBytes bytes (a longer name would not load back) and a name a loaded scene has.
     * Nothing is interned for a refused text.
     */
    [[nodiscard]] std::expected<PoolString, String> ValidateSceneName(const SceneManager& scenes, StringView text);

    /**
     * @brief Whether @p ref can be the node file a new scene starts with; the interned reference, an empty one for an empty text (no template), or the sentence a person and an agent read
     *
     * Refused: a text that is no node file reference (`IsValidNodeRef`) and a file that @p loader cannot load (missing, not a node file, a nested reference that cannot be used), with the loader's own
     * reason. Nothing is interned for a refused text.
     */
    [[nodiscard]] std::expected<PoolString, String> ValidateSceneTemplate(NodeFileLoaderRef loader, StringView ref);

    /**
     * @brief An empty scene named @p name that has not been Initialize()d: SceneManager::AddScene does it
     *
     * @param like The scene (the active one) whose default view size it takes, not that of a variant shown, so its UI lays out as the game's other scenes do; null for none
     */
    [[nodiscard]] IntrusivePtr<Scene> MakeNewScene(PoolString name, const Scene* like);

    /**
     * @brief Puts the scene @p name of @p scenes back to what the `SceneConfig` file says: every authored node of it is made anew, its view size and variants are taken, the other scenes and the
     * active one stay
     *
     * The file is read as a game start reads it (the cached config and the node-file images), so what was saved is there. A scene the file lacks, or one @p scenes lacks, answers false and changes
     * nothing. The swap is the one of a Stop (Edit/CLAUDE.md, "Play session"): ScenesWillRestoreEvent, the scene's nodes made anew, ScenesRestoredEvent. Not to be called while a scene updates or
     * draws.
     */
    [[nodiscard]] bool ReloadSceneFromConfig(SceneManager& scenes, PoolString name);

    /**
     * @brief The swap of ReloadSceneFromConfig with the new nodes taken from @p snapshot (SceneStateSnapshot::CaptureScene of the same @p name in another manager)
     *
     * The history of the scene edit history, when bound to that scene, loses its steps and counts the scene as saved: it holds what a file holds.
     *
     * @return false when @p scenes holds no scene @p name, or a node did not come back (the rest is restored)
     */
    [[nodiscard]] bool ReplaceSceneNodes(SceneManager& scenes, PoolString name, const SceneStateSnapshot& snapshot);

    /**
     * @brief Puts the whole of @p scenes back to what the `SceneConfig` file and the node files say, after they were written past the editor
     *
     * Every scene is a new object: one the file lacks goes, one it brings comes, and the active one stays by name (SceneManager::TakeScenes).
     * The node-file images are read again first. Between ScenesWillRestoreEvent and ScenesRestoredEvent; the scene edit history is emptied, its
     * steps name what is gone. Not to be called while a scene updates or draws.
     *
     * @return false, with nothing changed (the node-file images included), when the file gives no scene
     */
    [[nodiscard]] bool ReloadScenesFromConfig(SceneManager& scenes);

}  // namespace BECore

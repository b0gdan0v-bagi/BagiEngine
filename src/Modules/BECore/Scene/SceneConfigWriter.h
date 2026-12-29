#pragma once

#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ConfigManager;
    class Scene;
    class SceneManager;
    class SceneNode;

    /// What a note of WriteSceneToConfig says: a top-level instance written inline, an instance below a node whose link is lost, an authored node that
    /// is not saved, the element of the scene replaced whole, a reference that did not load and stays as written, why the scene is not written
    CORE_ENUM(SceneWriteNoteKind, uint8_t, WrittenInline, NestedLink, NotSaved, RewrittenWhole, KeptReference, Refused)

    /// A note of WriteSceneToConfig with what it is about
    struct SceneWriteNote {
        SceneWriteNoteKind kind = SceneWriteNoteKind::WrittenInline;
        /// The node of the written scene; null for the scene as a whole
        const SceneNode* node = nullptr;
        /// The line the string notes hold
        String text;
    };

    /// The `<scene>` of @p configRoot, the document element of SceneConfig, whose `name` is @p sceneName (an absent attribute reads as empty), or an
    /// invalid node
    [[nodiscard]] pugi::xml_node FindSceneElement(pugi::xml_node configRoot, StringView sceneName);

    /// The reason SaveSceneToConfig gives for a write that failed; the other reasons say what was refused and are worth telling a person
    inline constexpr StringView kSceneWriteFailedReason = "SceneConfig could not be written, the log says why";

    /// Whether a save compares the file with what the scene was loaded from (Compare), or writes over whatever it holds (Overwrite)
    CORE_ENUM(SceneSaveMode, uint8_t, Compare, Overwrite)

    /// Gives every scene of @p scenes its `<scene>` in @p configRoot as its Scene::GetSourceElement(), for a loader of the config
    void NoteSceneSources(SceneManager& scenes, pugi::xml_node configRoot);

    /**
     * @brief Whether the `<scene>` the SceneConfig of @p configs holds for @p scene is not the one @p scene was loaded from or last saved as
     *
     * True also for an element that is gone. False for a scene with no Scene::GetSourceElement(). Compares the cached document: what nobody read from
     * the disk is ConfigManager::GetConfigDiskState().
     */
    [[nodiscard]] bool SceneSourceChanged(const ConfigManager& configs, const Scene& scene);

    /// Whether the two scenes hold the same type and fields of their own, their nodes aside
    [[nodiscard]] bool SameSceneFields(const Scene& first, const Scene& second);

    /// How many authored nodes below @p root a save leaves out because a node above them was made at run time: the topmost of each such subtree. What a generated
    /// instance of a node file holds is not counted, as its maker makes it again
    [[nodiscard]] size_t CountAuthoredNodesLeftOut(const SceneNode& root);

    /**
     * @brief Writes @p scene into the document of SceneConfig, editing only its own `<scene>` element (matched by `name`;
     * an absent attribute reads as empty).
     *
     * The other `<scene>` elements, their order and the comments around them are not touched; a scene without an element is
     * appended to `<scenes>` in the **normal form** below, a missing `<scenes>` is created. An element that is there is patched
     * (PatchSceneElement, Scene/SceneElementPatch.h) from what it loads as to the live scene: only what differs is edited, so the
     * attribute order and spelling, the explicit defaults and the comments inside the `<scene>` stay as written, and an unchanged
     * scene leaves the element as it is. The patched element is read back; when it does not load as the live scene, or its type
     * is another, the element is replaced whole by the normal form and one line goes to @p notes.
     *
     * A `<node ref>` of the element that did not load (Scene::GetUnloadedReferences()) has nothing in the live scene, so it is held out of the patch
     * and stays as written (SceneUnloadedReferences.h), also when it would load by now; one line per reference goes to @p notes.
     *
     * **Refused**, with one note of the kind Refused that names the node file, where the written scene would lose such a reference: the element
     * that writes it would not be in the `<scene>` (what holds it was moved, removed or is written anew, or the element would be replaced whole);
     * an instance would be written inline while its node file nests a reference that does not load; a reference that a node file writes, and the
     * scene was built without, loads by now.
     *
     * The normal form, in which new elements are written: the attributes come from Scene::Serialize (a new reflected
     * field of Scene is saved without a change here), `type` from the scene's type name, the `<nodes>` from the live
     * hierarchy as Scene::PrepareForSave() (called here) leaves it.
     *
     * A top-level node that came from a node file (SceneNode::GetSourceRef()) is written as its `<node ref>` with only the
     * overrides that differ from the file, components and child nodes it gained or lost among them (BuildNodeReference,
     * Scene/SceneNodeInstance.h). When that is not possible (no @p loader, the file cannot be used, its type or a node field a
     * reference cannot override differs, components or children changed their order or cannot be told apart, the reference would
     * not load back as the live node) the node is written inline: its data is kept, its link to the file is not, and one line
     * goes to @p notes. The node files themselves are never edited. An instance below a node, at any depth, is written by the
     * same rule (AppendChildNodeElement): as a reference of its own below an inline node and among the children a reference
     * adds, as patches of the reference around it where that one's node file nests it; one whose link is lost gets a line of
     * its own, and what is around it stays as it would be.
     *
     * **Generated nodes** (SceneNode::IsGenerated(): made at run time by a component or by code) are left out with their subtrees, because
     * what made them makes them again at the next load, and an instance is not different from its file for having them. An authored
     * node below a generated one cannot be written: one line goes to @p notes. **Defaults** are left out of the normal form: a node or component field
     * equal to that of a freshly created object of the type, a scene attribute equal to that of a default Scene (`viewWidth="0"`). The patch writes no
     * default either: a field that goes back to its default leaves the element. The spacing of the file is XmlDocument::SaveToFile's business.
     *
     * Needs no ImGui; the node files are read only through @p loader (no CoreManager), so a test can run it on a document
     * of its own.
     *
     * @param configRoot Document element of SceneConfig (`<SceneManager>`, XmlNode::GetPugiNode() of the config)
     * @param scene Scene to write
     * @param loader Reads the node files of the instances; null writes every instance inline
     * @param notes Receives a line `node 'X': written inline, <reason>` for every instance whose link is lost and `node 'X': not saved, its parent was made at run time` for every authored node under
     * a generated one, the line of a whole rewrite and `node reference 'X': kept as written, ...`; may be null
     * @param details Receives the same notes with their kind and node; may be null
     * @param logName Who a message about reading the element of the file is logged as: a dry run is no save
     * @return false when @p configRoot is not a valid node or the write is refused (the document is left as it was); true when the element was written
     */
    bool WriteSceneToConfig(pugi::xml_node configRoot, Scene& scene, const NodeFileLoader* loader = nullptr, Vector<String>* notes = nullptr, Vector<SceneWriteNote>* details = nullptr,
                            StringView logName = "Scene save");

    /**
     * @brief The save of a scene that the editor's Save and `scene_save` share: WriteSceneToConfig into the `SceneConfig` document of @p configs, then ConfigManager::SaveConfig, so a content
     * overlay is honoured. The node files are read through the file system of @p configs; when that is the one of CoreManager's NodeFileImages, through those, which the loaded scenes were made from.
     *
     * Every note of the writer is logged as a warning. No node file and no `.ui.xml` is written. A failed write leaves the cached document as it was.
     * While the scenes are edited it writes what was authored (AuthoredView, `Edit/DrawWriteLedger.h`): what only a draw wrote stays in the live scene and out of the file.
     * Refused while PlaySession::IsSaveBlocked(), before anything is touched.
     *
     * With SceneSaveMode::Compare nothing is written over somebody else's change: refused when ConfigManager::CheckSave refuses the file, and when
     * SceneSourceChanged(). A change of another scene is in the cached document once it is reloaded, and the save keeps it. A save that wrote makes
     * the written element the source of @p scene.
     *
     * In both modes nothing is written when a load of the file's `<scene>` drops something for a size or nesting limit (NodeExpansion::cutByLimit), when
     * @p scene was built without such content (Scene::IsCutByLimit()), or when the result would be nested deeper than ReaderLimits::kMaxXmlNesting elements.
     * Nor when WriteSceneToConfig refuses to lose a reference that did not load; that reason is kept in @p scene (Scene::SetSaveRefusal()).
     *
     * @return The notes of the writer; or why nothing was saved: the save is blocked by a Play, there is no SceneConfig, it is a cooked file, the file or
     * the scene changed on disk, a limit of a content file, a reference that did not load and cannot be kept, or the write failed
     */
    std::expected<Vector<String>, StringView> SaveSceneToConfig(ConfigManager& configs, Scene& scene, SceneSaveMode mode = SceneSaveMode::Compare);

    /// The same with the node files of the instances read through @p nodeFiles, such as images of the caller's
    std::expected<Vector<String>, StringView> SaveSceneToConfig(ConfigManager& configs, Scene& scene, const NodeFileLoader& nodeFiles, SceneSaveMode mode = SceneSaveMode::Compare);

    /**
     * @brief Takes the `<scene>` named @p sceneName out of the `SceneConfig` document of @p configs, then ConfigManager::SaveConfig, so a content overlay is honoured
     *
     * Only that element goes: what the file says of the other scenes and the comments around them stay, and nothing of a loaded scene is written. A scene without an element (made and
     * never saved) is no error and writes nothing. Refused while PlaySession::IsSaveBlocked(). The loaded scene is the caller's to remove.
     *
     * @return why the element is still there: the save is blocked by a Play, there is no SceneConfig, it is a cooked file, ConfigManager::CheckSave
     * refuses the file, or the write failed (the cached document is then as it was)
     */
    std::expected<void, StringView> RemoveSceneFromConfig(ConfigManager& configs, StringView sceneName);

}  // namespace BECore

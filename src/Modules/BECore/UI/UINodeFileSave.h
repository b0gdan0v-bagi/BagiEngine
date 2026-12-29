#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class Scene;
    class SceneNode;
    class UICanvasComponent;
    class UIElement;

    /// How the save reaches the node files, so the unit holds no file system: @p ref is the reference of the node file (`nodes/MahjongHud`). Both return false with the reason in @p error
    struct UINodeFileIo {
        FunctionRef<bool(StringView ref, String& text, String& error)> read;
        FunctionRef<bool(StringView ref, StringView text, String& error)> write;
    };

    /// What a save of the UI edits did: the files written, the elements whose rect is now in a file, and one note per file or element that was left out (what the editor logs)
    struct UINodeFileReport {
        size_t filesWritten = 0;
        size_t elementsPatched = 0;
        Vector<String> notes;
        /// The notes about an edit that stays an override of the scene file, so a scene save loses nothing of it. Every other note is a failure
        size_t overridesKept = 0;
    };

    /**
     * @brief The text of the node file of @p node with the rects of the edited elements of its canvases written in
     *
     * Each element of @p edited that lies in a `UICanvasComponent` of @p node is found in the parsed @p fileText (UIRectFilePatch) and only the rect attributes that
     * differ from the live `style.rect` are edited (XmlTextPatch): every other byte of the file stays. An element that is not in the file as the scene has it (added in
     * code, another `type` or `name`) or a write that XmlTextPatch refuses is one note in @p notes and the others are still patched; a file that does not parse is one note.
     * Elements of other nodes are ignored.
     *
     * @param patched receives the new text, @p fileText when nothing changed
     * @param elementsPatched receives how many elements got an edit
     * @return true when @p patched differs from @p fileText
     */
    bool PatchNodeFileText(StringView fileText, const SceneNode& node, Span<const IntrusivePtr<UIElement>> edited, String& patched, size_t& elementsPatched, Vector<String>& notes);

    /// The canvases of @p node in the order of the node's components: their position here is the ordinal of the `<component>` in the node file.
    /// The type name has to match exactly, as the file's `type` does
    Vector<UICanvasComponent*> CanvasesOf(const SceneNode& node);

    /// How many elements of @p edited lie in a canvas of @p node (the inspector's "will be written" count)
    size_t CountEditedElements(const SceneNode& node, Span<const IntrusivePtr<UIElement>> edited);

    /// How many nodes of @p scene, at any depth, are instances of the node file @p ref: a file with more than one is never written by SaveUIRectsToNodeFiles
    size_t CountNodeInstances(Scene& scene, PoolString ref);

    /// True when a node above @p node is an instance of a node file. The rects of @p node then never go into a node file: the file around it or the scene may
    /// override the same rect, and a nested file is shared with that outer one
    bool IsInsideNodeInstance(const SceneNode& node);

    /// The references of the node files SaveUIRectsToNodeFiles would try to write for @p edited, each once: the node holds an edited element and stands inside no
    /// instance, the file has one instance in @p scene and the reference is valid. A reference whose edit only an override in the scene file takes is not listed
    Vector<PoolString> NodeFilesToPatch(Scene& scene, Span<const IntrusivePtr<UIElement>> edited);

    /**
     * @brief Writes the rect edits of @p edited into the node files their nodes came from
     *
     * For every node of @p scene with a source reference and a canvas that holds an edited element: the file is read with `io.read`, patched (PatchNodeFileText) and written with
     * `io.write` only when its text changed. A reference that more than one node of the scene uses is skipped with a note that names it and the count (the other instances would
     * change on the next load); so are an instance inside another (IsInsideNodeInstance) and a file that cannot be read or written, with the reason. Nodes written inline in the
     * scene file are not in the report: the scene file holds them.
     * Never throws and never stops at the first failure.
     */
    UINodeFileReport SaveUIRectsToNodeFiles(Scene& scene, Span<const IntrusivePtr<UIElement>> edited, const UINodeFileIo& io);

}  // namespace BECore

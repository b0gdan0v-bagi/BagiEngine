#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief Node files: a node of a scene kept in a file of its own and referenced by name from `SceneConfig.xml`.
     *
     * Inside `<nodes>` of a `<scene>` the element `<node ref="nodes/MahjongHud"/>` stands for the node in
     * `config/nodes/MahjongHud.xml`, whose document element is one `<node name=".." layer="..">` with `<components>`,
     * exactly as a node inside SceneConfig. The expansion replaces the reference by a copy of that element in the same
     * place, so the scene order (and with it the draw order and the input order) is the order of the references. The copy
     * loses the `contentVersion` attribute of the file's root: the live scene never sees it.
     *
     * A reference may override values of its instance (see ApplyNodeOverrides): the attributes `name` and `layer` of the
     * node and, inside `<components>`, attributes and child elements of the node file's components, matched by `type`.
     * It cannot add or remove a component or a field.
     *
     * ExpandNodeReference is shared by the scene expansion and `Scene::InstantiateNode`, so the overrides cannot differ
     * between them.
     *
     * Everything here works on pugixml documents: no CoreManager, no scene, no renderer. A bad reference never stops a
     * game: it is one error in NodeExpansion::errors, the reference element is dropped and the rest of the scene stays.
     */

    /// Name of the element that is a node and of the one that may be a reference
    inline constexpr StringView kNodeElementName = "node";

    /// The type a cooked node file is stamped with (what the cook of the file reads it as)
    inline constexpr StringView kNodeRootType = "SceneNode";

    /// Attribute of `<node>` that names its type; none is a plain SceneNode
    inline constexpr StringView kNodeTypeAttribute = "type";

    /// Attribute of `<node>` that makes it a reference
    inline constexpr StringView kNodeRefAttribute = "ref";

    /// Attributes of a reference that replace the same attribute of the node file's `<node>`. An instance that differs from its
    /// file in another field of the node is saved inline (BuildNodeReference)
    inline constexpr Array<StringView, 2> kNodeOverrideAttributes = {"name", "layer"};

    /// Attribute that the expansion may set on the copy of a node file's `<node>`: the reference it came from. The live
    /// SceneNode keeps it (`GetSourceRef`) so the scene editor can write the node back as a reference
    inline constexpr StringView kNodeSourceAttribute = "sourceRef";

    /// The element of a `<scene>` that holds its nodes: the only place of a reference
    inline constexpr StringView kNodesElementName = "nodes";

    /// The element of an inline `<node>` that holds its child nodes
    inline constexpr StringView kChildrenElementName = "children";

    /// The element of a `<node>` that holds its components (the only child of a reference, one per component to override), and its children
    inline constexpr StringView kComponentsElementName = "components";
    inline constexpr StringView kComponentElementName = "component";

    /// Attribute of `<component>` that names its type (in the node file and in the override)
    inline constexpr StringView kComponentTypeAttribute = "type";

    /// Mount point of the node files; a reference `a/b` is the file `config/a/b.xml` (or `config/a/b.bin`)
    inline constexpr StringView kNodeFilesMountPoint = "config";

    inline constexpr StringView kNodeFileExtension = ".xml";

    /// The cooked form of a node file (`BECore/Config/CLAUDE.md`, "Binary configs"): a stamped binary document whose root is a SceneNode
    inline constexpr StringView kNodeBinaryExtension = ".bin";

    /**
     * @brief Fills @p out (document element: the `<node>`) with the parsed node file of @p ref, which passed IsValidNodeRef
     *
     * @return false, with the reason in @p error, when the file cannot be read, parsed or is not a node file
     */
    using NodeFileLoaderSignature = bool(StringView ref, pugi::xml_document& out, String& error);

    /// A loader that is made once and kept (a factory result, a member of a test)
    using NodeFileLoader = MoveOnlyFunction<NodeFileLoaderSignature>;

    /// A loader as a parameter that is only called during the call (it is passed down, never stored)
    using NodeFileLoaderRef = FunctionRef<NodeFileLoaderSignature>;

    /// The result of an expansion: how many references were replaced and one message per reference that was not
    struct NodeExpansion {
        size_t expanded = 0;
        Vector<String> errors;  // each names the scene and the reference

        bool Ok() const {
            return errors.empty();
        }
    };

    /**
     * @brief True when @p ref is a reference: segments of `[A-Za-z0-9_-]` separated by `/`
     *
     * No empty segment, no `.` or `..`, no leading `/`, no `\`, no extension (the dot is not in the alphabet).
     */
    bool IsValidNodeRef(StringView ref);

    /**
     * @brief Merges the overrides of a node reference into the `<node>` of its file
     *
     * - The attributes `name` and `layer` of @p reference replace (or add) the same attribute of @p node; `ref` is the
     *   reference itself; any other attribute is an error.
     * - The only child element of @p reference is one `<components>`, whose only children are `<component type="..">`.
     *   Each is merged into the component of @p node with the same `type`: an attribute other than `type` replaces (or
     *   adds) the attribute of the file's component, a child element replaces, whole, the child elements of the same name
     *   (at the place of the first, appended when there is none). No deep merge.
     * - A field is overridden whole in either spelling: the file's attribute and its child elements of that name are
     *   removed first, then the spelling of the override is written, so exactly one remains.
     * - No adding and no removing: a `type` that @p node has no component of is an error. A duplicate `type`, a field
     *   of one component written in both spellings, a child other than `components` / `component`, a second `<components>`
     *   and a `component` without `type` are errors. Text and comments are ignored.
     *
     * The whole reference is checked before anything changes: on false @p node is untouched and @p error holds the reason.
     */
    bool ApplyNodeOverrides(pugi::xml_node node, pugi::xml_node reference, String& error);

    /**
     * @brief Expands one `<node ref="..">` element into a copy of its file's `<node>`
     *
     * Checks IsValidNodeRef, loads the file with @p loader, merges the overrides (ApplyNodeOverrides) and leaves in @p out
     * a document whose only element is a copy of the file's `<node>` without `contentVersion`. With @p markSource the copy
     * carries `sourceRef="<ref>"` (kNodeSourceAttribute). @p reference is not changed.
     *
     * @return false when the reference cannot be used (invalid, file missing or wrong, invalid override); @p out is then
     *         empty and @p error holds the reason
     */
    bool ExpandNodeReference(pugi::xml_node reference, NodeFileLoaderRef loader, bool markSource, pugi::xml_document& out, String& error);

    /**
     * @brief Replaces every `scenes/scene/nodes/node[@ref]` of @p configRoot by the node of its file
     *
     * The copy of the file's document element, with the overrides of the reference applied (ApplyNodeOverrides), takes
     * the place of the reference. A reference that cannot be used (invalid, a file that is missing, does not parse or is
     * not a node file, an invalid override) is removed and recorded in the result, never half applied; the other nodes of
     * the scene are kept in order. Elements without `ref` and documents without references are left as they are.
     *
     * @p loader is asked once per distinct reference of the call, its failure too: every reference to a file that did not
     * load gets its own error with the same reason.
     *
     * @param configRoot Document element of SceneConfig (`<SceneManager>`)
     * @param markSource Every expanded node gets kNodeSourceAttribute (what LoadSceneManager wants); tools that read the
     *        file leave it false, so the document they see is the plain inline one
     */
    NodeExpansion ExpandNodeReferences(pugi::xml_node configRoot, NodeFileLoaderRef loader, bool markSource = false);

    /**
     * @brief Loader that reads `<baseDirectory>/<ref>.xml`, for tools and tests that have only a folder
     *
     * Checks IsValidNodeRef and that the document element is `node` without a `ref` attribute. It does **not** check the
     * content version (`BECore/Config/ContentVersion.h`): tools and tests with a folder read files of any version.
     */
    NodeFileLoader MakeDirectoryNodeLoader(Path baseDirectory);

    /**
     * @brief Loader that finds `config/<ref>.xml` or `config/<ref>.bin` through the content layers
     *
     * Layers are walked from the top and the first that has the reference wins, whatever the extension: a file of the game
     * replaces the engine's. A `.xml` and a `.bin` of the reference in one layer is an error (the reason names both) and no
     * lower layer is tried: a stale file under an error is worse than a missing one. When no layer has either, the path
     * `FileSystem::ResolvePath` gives for the `.xml` is tried.
     *
     * An `.xml` gets the same checks as MakeDirectoryNodeLoader, and a content version that is not kContentVersion is
     * refused (the reason names the file, the versions and the migration command). A `.bin` is read with a
     * BinaryDeserializer, must carry a content stamp of the type `SceneNode` that this program accepts (the cook checked the
     * content version) and is written to the output as the `<node>` element of that node, so ApplyNodeOverrides,
     * ExpandNodeReference and `Scene::InstantiateNode` mean the same on a cooked node as on its XML. @p fs must outlive the loader.
     */
    NodeFileLoader MakeFileSystemNodeLoader(const FileSystem& fs);

    /// The `.xml` that MakeFileSystemNodeLoader reads for @p ref, or why there is none to edit: no file, a cooked one, both forms in one layer, a bad reference
    std::expected<Path, String> FindEditableNodeFile(const FileSystem& fs, StringView ref);

    /**
     * @brief Whether @p root, the document element of a parsed file, is that of a node file the loaders take: a `<node>` that is no reference and, when
     * @p versionLabel (which names the file in the reason) is not empty, of this engine's content version
     */
    std::expected<void, String> CheckNodeFileRoot(pugi::xml_node root, StringView versionLabel = {});

    /**
     * @brief Parses a `SceneConfig.xml` and expands its node references next to it (`<folder of the file>/<ref>.xml`)
     *
     * What a test or a tool that reads the file calls instead of `pugi::xml_document::load_file`. A file that does not
     * exist or does not parse is an error in the result and leaves @p out empty.
     */
    NodeExpansion LoadSceneDocument(const Path& sceneConfigFile, pugi::xml_document& out);

}  // namespace BECore

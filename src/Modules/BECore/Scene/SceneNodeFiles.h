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
     * Where a node stands, the element `<node ref="nodes/MahjongHud"/>` stands for the node in
     * `config/nodes/MahjongHud.xml`, whose document element is one `<node name=".." layer="..">` with `<components>` and
     * `<children>`, exactly as a node inside SceneConfig. The expansion replaces the reference by a copy of that element in
     * the same place, so the scene order (and with it the draw order and the input order) is the order of the references.
     * The copy loses the `contentVersion` attribute of the file's root: the live scene never sees it.
     *
     * A node stands in the `<nodes>` of a `<scene>`, in the `<children>` of a node (an inline one, one of a node file) and
     * where a patch of a node puts one (`Overrides/CLAUDE.md`, "Nesting"). A `node` element anywhere else, such as in a
     * field of a component, is data. So references nest, and the files can refer to each other in a circle: that, and
     * more nesting than the limits below, drops the reference that goes too far.
     *
     * A reference may override values of its instance (see ApplyNodeOverrides): the attributes of
     * `kNodeOverrideAttributes`, whole fields of the node file's components and, with patch elements, single fields, list items, components and
     * child nodes at any depth (`Overrides/CLAUDE.md`).
     *
     * ExpandNodeReference is shared by the scene expansion and `Scene::InstantiateNode`, so the overrides cannot differ
     * between them.
     *
     * Everything here works on pugixml documents: no CoreManager, no scene, no renderer. A bad reference never stops a
     * game: it is one error in NodeExpansion::errors, the reference element is dropped from the result (a save keeps it in
     * the file, SceneUnloadedReferences.h) and the rest of the scene stays, the rest of the instance it is nested in too.
     * A patch whose target the file does not have is only a warning (NodeExpansion::warnings) and the instance stays.
     *
     * A content file is untrusted input, so two limits hold besides those of the nesting: a file over
     * ReaderLimits::kMaxXmlDocumentBytes or nested deeper than ReaderLimits::kMaxXmlNesting elements is refused whole, and
     * what files or patches compose deeper than that is cut out of the result. Each of these, and a reference past a limit
     * of the nesting, sets `cutByLimit`: the result then holds less than its files say, and must not be saved over them.
     */

    /// Name of the element that is a node and of the one that may be a reference
    inline constexpr StringView kNodeElementName = "node";

    /// The type a cooked node file is stamped with (what the cook of the file reads it as)
    inline constexpr StringView kNodeRootType = "SceneNode";

    /// Attribute of `<node>` that names its type; none is a plain SceneNode
    inline constexpr StringView kNodeTypeAttribute = "type";

    /// Attribute of `<node>` that makes it a reference
    inline constexpr StringView kNodeRefAttribute = "ref";

    /// Attribute that the expansion may set on the copy of a node file's `<node>`: the reference it came from. The live
    /// SceneNode keeps it (`GetSourceRef`) so the scene editor can write the node back as a reference
    inline constexpr StringView kNodeSourceAttribute = "sourceRef";

    /// The ids references name a node by (`SceneNode::GetRefId`, `GetInstanceId`)
    inline constexpr StringView kNodeRefIdAttribute = "refId";
    inline constexpr StringView kNodeInstanceIdAttribute = "instanceId";

    /// Attributes of a reference that replace the same attribute of the node file's `<node>`. An instance that differs from its
    /// file in another field of the node is saved inline (BuildNodeReference)
    inline constexpr Array<StringView, 3> kNodeOverrideAttributes = {"name", "layer", kNodeInstanceIdAttribute};

    /// The element of a `<scene>` that holds its nodes
    inline constexpr StringView kNodesElementName = "nodes";

    /// The element of a `<node>` that holds its child nodes
    inline constexpr StringView kChildrenElementName = "children";

    /// The element of a `<node>` that holds its components; in a reference it holds one `<component>` per component to override
    inline constexpr StringView kComponentsElementName = "components";
    inline constexpr StringView kComponentElementName = "component";

    /// Attribute of `<component>` that names its type (in the node file and in the override)
    inline constexpr StringView kComponentTypeAttribute = "type";

    /// The field that tells apart the components of a type that allows several (IComponent::AllowsSeveral()), in a file and in a JSON entry
    inline constexpr StringView kSeveralIdentityAttribute = "script";

    /// The attributes of an item of a list in a field that say what the rest of it is read into: its class, and the alternative of a variant
    inline constexpr Array<StringView, 2> kValueItemIdentity{kComponentTypeAttribute, "index"};

    /// The same for a `<node>` as a file writes it: its class and, for a reference, the node file
    inline constexpr Array<StringView, 2> kFileNodeIdentity{kNodeTypeAttribute, kNodeRefAttribute};

    /// The same for a node of a serialized form that names the instances (kNodeSourceAttribute)
    inline constexpr Array<StringView, 2> kSourcedNodeIdentity{kNodeTypeAttribute, kNodeSourceAttribute};

    /// Whether @p left and @p right agree in every attribute of @p identity: two items of one key that differ in one are not the same item
    bool SameItemIdentity(pugi::xml_node left, pugi::xml_node right, Span<const StringView> identity);

    /// Mount point of the node files; a reference `a/b` is the file `config/a/b.xml` (or `config/a/b.bin`)
    inline constexpr StringView kNodeFilesMountPoint = "config";

    inline constexpr StringView kNodeFileExtension = ".xml";

    /// The cooked form of a node file (`BECore/Config/CLAUDE.md`, "Binary configs"): a stamped binary document whose root is a SceneNode
    inline constexpr StringView kNodeBinaryExtension = ".bin";

    /// What a loader's error starts with when it refused a node file for its size or depth, and not for what the file says
    inline constexpr StringView kNodeFileLimitError = "the node file is past a limit: ";

    /// The most node files that may be open one inside the other; a content file is untrusted input
    inline constexpr size_t kMaxNodeNestingDepth = 16;

    /// The most references one call of an expansion takes up from inside node files, usable or not: files that name each other
    /// several times multiply without any cycle
    inline constexpr size_t kMaxNestedNodeReferences = 16384;

    /**
     * @brief Fills @p out (document element: the `<node>`) with the parsed node file of @p ref, which passed IsValidNodeRef
     *
     * @return false, with the reason in @p error, when the file cannot be read, parsed or is not a node file. A reason that
     * starts with kNodeFileLimitError marks the expansion as cut by a limit
     */
    using NodeFileLoaderSignature = bool(StringView ref, pugi::xml_document& out, String& error);

    /// A loader that is made once and kept (a factory result, a member of a test)
    using NodeFileLoader = MoveOnlyFunction<NodeFileLoaderSignature>;

    /// A loader as a parameter that is only called during the call (it is passed down, never stored)
    using NodeFileLoaderRef = FunctionRef<NodeFileLoaderSignature>;

    /// Calls @p visit with every `<node>` of @p list, such as a `<children>`; @p visit may replace or remove the one it is given
    void VisitListedNodes(pugi::xml_node list, FunctionRef<void(pugi::xml_node)> visit);

    /// VisitListedNodes() of every `<children>` of the `<node>` @p node
    void VisitChildNodes(pugi::xml_node node, FunctionRef<void(pugi::xml_node)> visit);

    /**
     * @brief The node files whose content is being read, outermost first: none for the text of a scene, `{F}` for the content of
     * the node file F. A reference written there must name none of them (it would close a cycle)
     */
    using NodeFileChain = Span<const StringView>;

    /// A reference that an expansion dropped
    struct UnloadedReference {
        String scene;  // the name of the scene that was built without it
        String ref;
        String reason;         // the loader's
        String element;        // the `<node ref>` as XmlFieldDiff::CompactText
        Vector<String> chain;  // the NodeFileChain it was written in
        bool inText = false;   // the text of the scene writes it
        bool patched = false;  // and brings it by a patch
    };

    /// What an expansion meets below one reference and leaves that reference standing
    struct NestedNodeFindings {
        Vector<String> errors;    // one per nested reference that was dropped; each names it
        Vector<String> warnings;  // of patches written in node files, which the reference only brings with it
        // Again those warnings of the reference's own text whose `patch-set` or `patch-add` was skipped: what it writes is not in the result
        Vector<String> skippedWrites;
        bool cutByLimit = false;             // NodeExpansion::cutByLimit
        Vector<UnloadedReference> unloaded;  // one per nested reference that was dropped, but for those a limit cut
    };

    /// The result of an expansion: how many references were replaced, one message per reference that was not and per patch
    /// that was skipped or placed elsewhere
    struct NodeExpansion {
        size_t expanded = 0;       // of the references written where the expansion was asked to look, not of those node files bring
        Vector<String> errors;     // each names the reference, and the scene where there is one
        Vector<String> warnings;   // the same, of references that were replaced
        bool cutByLimit = false;   // something is missing from the result for a limit (an error says what)
        Vector<String> cutScenes;  // the names of the scenes ExpandNodeReferences cut something from

        Vector<UnloadedReference> unloaded;  // one per reference that was dropped, but for the nested ones a limit cut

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
     * @brief The reference of the node file at the virtual path @p path (`config/nodes/X.xml` gives `nodes/X`)
     *
     * Empty for a path that is no `.xml` (ASCII case ignored) or does not literally start with kNodeFilesMountPoint and `/`: `.` and `..` are not
     * folded, because the reference is cut out of the text as it is. A view into @p path, not checked by IsValidNodeRef.
     */
    [[nodiscard]] StringView NodeRefOfPath(StringView path);

    /**
     * @brief Merges the overrides of a node reference into the `<node>` of its file
     *
     * - The attributes of `kNodeOverrideAttributes` on @p reference replace (or add) the same attribute of @p node; `ref` is the
     *   reference itself; any other attribute is an error.
     * - The child elements of @p reference are one `<components>` at most, whose only children are `<component type="..">`,
     *   and patch elements (`Overrides/NodeOverridePatch.h`) whose paths start at @p node.
     * - Each `<component>` is merged into the component of @p node with the same `type` (MergeOverrideFields: a field is
     *   replaced whole in either spelling, no deep merge), then its own patch elements, whose paths start at that
     *   component, are applied to it. A `type` that @p node has no component of is an error.
     * - The patch elements of @p reference itself are applied after every `<component>`, in document order.
     * - A reference a patch brings with it stays as written: only the expansion, which has a loader, replaces it.
     * - A duplicate `type`, a field of one component written in both spellings, a child element of another name, a second
     *   `<components>`, a `component` without `type` and a patch element that is not well formed are errors. Text and
     *   comments are ignored.
     *
     * The whole reference is checked before anything changes: on false @p node is untouched and @p error holds the reason.
     *
     * @param warnings When not null, receives one message per patch that was skipped or placed elsewhere (ApplyNodePatches)
     */
    bool ApplyNodeOverrides(pugi::xml_node node, pugi::xml_node reference, String& error, Vector<String>* warnings = nullptr);

    /**
     * @brief Expands one `<node ref="..">` element into a copy of its file's `<node>`
     *
     * Checks IsValidNodeRef, loads the file with @p loader, expands the references in the `<children>` of the copy, merges
     * the overrides (ApplyNodeOverrides), expanding what a patch brings before the next patch applies, and leaves in @p out
     * a document whose only element is that copy without `contentVersion`. With @p markSource the copy and every nested
     * instance carry `sourceRef="<ref>"` (kNodeSourceAttribute). @p reference is not changed.
     *
     * A nested reference that cannot be used is dropped alone; the call still succeeds.
     *
     * @param warnings Of the patches written in @p reference, those of the references it nests included; appended to
     * @param nested What else was met below; appended to. Without it that is lost
     * @param chain The node files whose content @p reference is written in
     * @return false when the reference cannot be used (invalid, in @p chain, file missing or wrong, invalid override);
     *         @p out is then empty and @p error holds the reason
     */
    bool ExpandNodeReference(pugi::xml_node reference, NodeFileLoaderRef loader, bool markSource, pugi::xml_document& out, String& error, Vector<String>* warnings = nullptr,
                             NestedNodeFindings* nested = nullptr, NodeFileChain chain = {});

    /**
     * @brief Replaces every reference in the `<children>` of the `<node>` @p node, at any depth, as ExpandNodeReference does
     *
     * For a node that is no reference itself: the node of a node file, an inline node of a scene. A reference that cannot be
     * used is removed and recorded in the result.
     *
     * @param chain The node files whose content @p node is written in
     */
    NodeExpansion ExpandChildReferences(pugi::xml_node node, NodeFileLoaderRef loader, NodeFileChain chain = {}, bool markSource = false);

    /**
     * @brief Replaces every reference of the scenes of @p configRoot by the node of its file: those in `<nodes>` and those
     * below the inline nodes
     *
     * The copy of the file's document element, with the references below it expanded and the overrides of the reference
     * applied (ApplyNodeOverrides), takes the place of the reference. A reference that cannot be used (invalid, a file that
     * is missing, does not parse or is not a node file, an invalid override, a cycle, a limit) is removed and recorded in
     * the result, never half applied; the other nodes are kept in order. Elements without `ref` and documents without
     * references are left as they are.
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
     * @brief Loader that reads `<baseDirectory>/<ref>.xml`, for tools and tests that have only a folder, with the limits of a content file
     *
     * Checks IsValidNodeRef and that the document element is `node` without a `ref` attribute. It does **not** check the
     * content version (`BECore/Config/ContentVersion.h`): tools and tests with a folder read files of any version.
     */
    NodeFileLoader MakeDirectoryNodeLoader(Path baseDirectory);

    /// The file that stands for a node reference
    struct NodeFileLocation {
        Path file;            // empty when there is none
        bool cooked = false;  // a `.bin`
    };

    /**
     * @brief The file MakeFileSystemNodeLoader reads for @p ref, or why none can be read: a bad reference, both forms in one layer
     *
     * Reads nothing of the file. Safe on any thread; a mount or an unmount beside it may change what it finds.
     */
    std::expected<NodeFileLocation, String> FindNodeFile(const FileSystem& fs, StringView ref);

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
     * content version) and is written to the output as the `<node>` element of that node, the instances it nests inline with their
     * `sourceRef` (the cook expanded them), so ApplyNodeOverrides, ExpandNodeReference and `Scene::InstantiateNode` mean the same on
     * a cooked node as on its XML. @p fs must outlive the loader.
     */
    NodeFileLoader MakeFileSystemNodeLoader(const FileSystem& fs);

    /// Loader of a read that has no node files: every load fails with @p reason
    NodeFileLoader MakeFailingNodeLoader(StringView reason);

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
     * exist, does not parse or is past the size or depth limit of a content file is an error in the result and leaves @p out
     * empty.
     */
    NodeExpansion LoadSceneDocument(const Path& sceneConfigFile, pugi::xml_document& out);

}  // namespace BECore

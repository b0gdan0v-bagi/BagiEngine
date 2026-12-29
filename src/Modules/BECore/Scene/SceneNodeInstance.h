#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class BinaryDeserializer;

    /**
     * @brief Reads one `<node>` element into a new SceneNode, as the scene loader reads a node of a scene file
     *
     * A `type` attribute picks the SceneNode subclass of that name through its factory; an unknown one is a deserializer error and a plain node.
     * The node is not wired to any scene: no `OnAttached` (Scene::InstantiateNode does that). A deserializer error
     * (a malformed value, an unknown type of @p nodeEl itself) is logged with @p what, and what could be read is kept. So is each unknown component or child
     * node type, as one LOG_ERROR however many elements have it (LogUnknownTypes).
     *
     * @param nodeEl The `<node>` element, usually the copy ExpandNodeReference made
     * @param what Names the node in the log messages (`Scene 'Main': nodes/Hud`)
     */
    IntrusivePtr<SceneNode> DeserializeNode(pugi::xml_node nodeEl, StringView what);

    /// The same from any deserializer positioned at the root scope of a node (a cooked node file): the one place that builds a SceneNode from a reader
    IntrusivePtr<SceneNode> DeserializeNode(IDeserializer& deserializer, StringView what);

    /// One LOG_ERROR that names @p what for each type @p deserializer read as its plain base class (IDeserializer::GetUnknownTypes())
    void LogUnknownTypes(StringView what, const IDeserializer& deserializer);

    /**
     * @brief The node of a cooked node file that @p reader holds, once it passed the content stamp of a node
     *
     * @param loaded What the load of @p reader answered
     * @param label Names the file in the reason
     * @return Null, with the reason in @p error, for bytes that are no document, another stamp or none
     */
    IntrusivePtr<SceneNode> ReadCookedNode(BinaryDeserializer& reader, bool loaded, StringView label, String& error);

    /**
     * @brief Reads @p fileNode, a `<node>` element of a text whose chain is @p chain (NodeFileChain), as a load of that text does: the references at and
     * below it expanded and marked with their source. @p fileNode is not changed
     *
     * @param dropped Receives a message per reference below it that was dropped; appended to
     * @return Null when it loads as nothing: it is a reference that cannot be used
     */
    IntrusivePtr<SceneNode> LoadFileNode(pugi::xml_node fileNode, NodeFileLoaderRef loader, NodeFileChain chain, StringView what, Vector<String>* dropped = nullptr);

    /**
     * @brief Reads one `<component type="..">` element into a new component, as the loader reads one of a node: Deserialize, then Initialize
     *
     * Nothing attaches it (SceneNode::InsertComponent). Empty, with one LOG_ERROR that names @p what, for an element without a type the factory can
     * create; a field that cannot be read is logged too and the component is returned with what could be read.
     */
    IntrusivePtr<IComponent> DeserializeComponent(pugi::xml_node componentEl, StringView what);

    /// What AppendNodeElement leaves out beyond what it always does; the default writes every node and every component field that is saved (IComponent::IsFieldSaved)
    struct NodeWriteOptions {
        /// Leaves out every generated descendant (SceneNode::IsGenerated()) with its subtree: the code that made it makes it again at the next load. The node given is always written
        bool skipGenerated = false;

        /// Leaves out every component field that a freshly created component of the same type (AbstractFactory, not initialized, not attached: the state the loader
        /// reads the fields into) serializes the same way, so a file keeps only what the author set and loads back to the same values. A component whose fields are
        /// all defaults is `<component type=".."/>`. A type the factory cannot create writes all its fields; a field of an emptied list is written as an empty element
        bool skipDefaults = false;

        /// Writes the fields a component does not save too: for an element that stands for what was read and not for a file to write, such as a cooked node file
        bool keepUnsavedFields = false;

        /// Leaves out every descendant that is on its way out (SceneNode::IsPendingRemoval()), for a copy of a node
        bool skipPendingRemoval = false;

        /// Writes the node file of every instance as `sourceRef`, so that what is read back are instances: for such an element too, a content file never holds one
        bool keepSourceRefs = false;
    };

    /// What a copy of a node is read from (Scene::DuplicateNode, Scene::CopyNode); whatever pairs a copy with its original asks IsLeftOut() with it
    inline constexpr NodeWriteOptions kNodeCopyOptions{.skipGenerated = true, .skipPendingRemoval = true, .keepSourceRefs = true};

    /// Whether AppendNodeElement() writes nothing of @p descendant and of what is below it
    [[nodiscard]] bool IsLeftOut(const SceneNode& descendant, const NodeWriteOptions& options);

    /**
     * @brief Appends to @p parent the `<component type="..">` element of @p component with its serialized fields: the form it has in a scene file
     *
     * Of @p options only `skipDefaults` and `keepUnsavedFields` apply.
     */
    void AppendComponentElement(pugi::xml_node parent, const IComponent& component, const NodeWriteOptions& options = {});

    /// What @p component, of a class that allows several (IComponent::AllowsSeveral()), holds in kSeveralIdentityAttribute as a file writes it
    [[nodiscard]] PoolString SeveralIdentityOf(const IComponent& component);

    /**
     * @brief Appends to @p parent the `<node>` element of @p node and, in `<children>`, of every node below it: the inline form of a scene file
     *
     * In this order: `type` (only for a SceneNode subclass), `name`, the node's other own fields, `<components>` (each with its serialized fields)
     * and `<children>`, the last two only when there are any, their entries in the tree's order; `<children>` is written only when a child is written.
     * DeserializeNode reads it back.
     *
     * The own fields are whatever the node's virtual `Serialize` writes besides the two lists, so a new reflected field needs nothing here.
     * Whatever @p options says, one that equals that of a freshly made node of the same type is left out (XmlFieldDiff); `name` is always written,
     * `sourceRef` only with `keepSourceRefs` (in a file a link is a `<node ref>`, AppendChildNodeElement).
     */
    void AppendNodeElement(pugi::xml_node parent, const SceneNode& node, const NodeWriteOptions& options = {});

    /// An instance at or below a written node whose link to its node file the written text does not keep: its data is kept
    struct LostNodeLink {
        const SceneNode* node = nullptr;
        String reason;
    };

    /**
     * @brief Appends to @p parent the `<node>` of @p node as a file keeps it below another node: an instance (SceneNode::GetSourceRef()) as its
     * `<node ref name="..">` with the overrides (BuildNodeReference), any other node inline with its children by the same rule
     *
     * Inline is the form of AppendNodeElement without defaults and generated descendants. An instance that no reference can say is written so too
     * and added to @p lost, as are the instances whose link is lost further below. A reference always carries `name`: the selectors of patches and
     * the pairing of a save read it from the text.
     *
     * @param chain The node files whose content the written text is (NodeFileChain)
     */
    void AppendChildNodeElement(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, NodeFileChain chain, Vector<LostNodeLink>& lost);

    /// As AppendChildNodeElement for a node that is written inline whether or not it is an instance, such as the node of a node file: only what is below it may be a reference
    void AppendInlineNodeElement(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, NodeFileChain chain, Vector<LostNodeLink>& lost);

    /**
     * @brief Whether @p other holds the data of @p live: every own field, every component field that @p live saves and the authored children, the same way,
     * instances told apart by their node files. As BuildNodeReference compares
     */
    bool HoldsSameData(const SceneNode& live, const SceneNode& other);

    /**
     * @brief Appends to @p nodesEl the `<node ref="..">` that stands for @p live: its node file and the smallest overrides
     *
     * The reference is the node's SceneNode::GetSourceRef(). What differs from the node file is the override; what equals it is
     * left out, so an untouched instance is a bare `<node ref="..."/>`.
     *
     * - **Baseline:** the node file expanded without overrides, the instances it nests included, and read with DeserializeNode, so both
     *   sides go through the same serializer and compare whatever spelling the file uses (`color=".."` or `<color>`). Both are serialized
     *   without the fields the live component at the same place does not save, generated nodes left out.
     * - **Node level:** the attributes of `kNodeOverrideAttributes` are written only when they differ. A reference can override nothing else of the node itself,
     *   so it refuses when the type or another own field differs from the baseline's.
     * - **Components and child nodes:** diffed against the file's own element (AppendNodeTreeDiff, `Overrides/CLAUDE.md`):
     *   single fields and list items as patch elements where they can be said so, components and children removed and
     *   added, a new child as AppendChildNodeElement writes it. What did not change is not named. It refuses where no
     *   reference can say the change.
     * - **Round trip:** the reference just built is expanded again and read; its own text must expand with no warning (what
     *   the node files bring with them does not count) and its node, with its components and authored children, must
     *   serialize equal to the live one. Failing that, each differing field is written whole (NodeOverrideDepth::WholeFields)
     *   and checked the same way; failing that too, it refuses. So whatever is written loads back with the data of the live
     *   node; the instances below it that do not load as instances of their files are reported in @p lost.
     *
     * @param live The node; it needs a non-empty source reference
     * @param loader Reads the node files
     * @param nodesEl The element that receives the reference; untouched on false
     * @param reason Receives why the node cannot be written as a reference
     * @param chain The node files whose content the written text is: none for a scene
     * @param lost On true, receives the instances below @p live whose link the reference does not keep; appended to
     * @return false when it cannot (no source reference, the file cannot be used, the difference cannot be said with a reference, the round trip fails)
     */
    bool BuildNodeReference(const SceneNode& live, NodeFileLoaderRef loader, pugi::xml_node nodesEl, String& reason, NodeFileChain chain = {}, Vector<LostNodeLink>* lost = nullptr);

}  // namespace BECore

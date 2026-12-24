#pragma once

#include <BECore/Dump/StateDump.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    class Scene;
    class SceneManager;

    /**
     * @brief Appends to @p body the `<scenes>` part of a dump: the whole tree of every loaded scene of @p scenes, without the nodes pending removal, with what
     * each component says of its run state (IComponent::SaveRunState()); what one cannot write goes to @p unsaved
     *
     * @return how many of the tweens that run the components start again from their run states
     */
    [[nodiscard]] size_t AppendSceneDump(pugi::xml_node body, const SceneManager& scenes, Vector<StateDumpUnsaved>& unsaved);

    /**
     * @brief The scenes of a dump with every node read into a detached one, so that whatever can be refused is refused before a live node is touched
     *
     * What comes back and what does not: `CLAUDE.md` of this folder, "Scenes". Reading needs the registered node and component types, no loaded scene.
     */
    class SceneDump {
    public:
        /// Reads the `<scenes>` part of @p body, which outlives the result
        [[nodiscard]] static std::expected<SceneDump, StateDumpError> Read(pugi::xml_node body);

        /// Invalid when @p scenes has not loaded one of the dumped scenes
        [[nodiscard]] std::expected<void, StateDumpError> CheckLoaded(const SceneManager& scenes) const;

        /**
         * @brief Replaces what the dumped scenes of @p scenes hold and activates the scene that was active
         *
         * The nodes die here unless somebody holds them, so whoever keeps a pointer into these scenes drops it first. Not to be called while a scene
         * updates or draws. LoadStateDump() (Dump/AppDump.h) does both.
         *
         * @return false when a node did not come back or a scene is not loaded: each is one LOG_ERROR and the rest is loaded
         */
        [[nodiscard]] bool Apply(SceneManager& scenes) const;

    private:
        struct Node {
            pugi::xml_node element;          ///< in the body that was read
            IntrusivePtr<SceneNode> fields;  ///< the node without its children, never in a scene: what a live node takes its values from
            Vector<Node> children;           ///< the generated ones too, in the order of the dump
        };

        /// A live node that took the dumped values of @c node
        struct Matched {
            IntrusivePtr<SceneNode> live;
            const Node* node = nullptr;
        };

        struct KeptScene {
            PoolString name;
            Node root;
        };

        [[nodiscard]] static std::expected<Node, StateDumpError> ReadNode(pugi::xml_node element);
        /// Appends the `<node>` of @p node without the generated nodes below it: what a load of it makes before its components make their own
        static void AppendAuthored(pugi::xml_node parent, const Node& node);
        /// Gives @p fresh, read from AppendAuthored(), and what is below it the values no element says
        static void CopyRunValues(SceneNode& fresh, const Node& node);
        /// Makes the node of @p node with its authored descendants under @p parent; null when the scene refuses it
        [[nodiscard]] static SceneNode* Insert(Scene& scene, SceneNode& parent, const Node& node);
        /// Gives @p live the dumped values and components, and its subtree the dumped nodes; false when one could not be made
        [[nodiscard]] static bool Match(Scene& scene, SceneNode& live, const Node& node, Vector<Matched>& matched);
        static void MatchComponents(SceneNode& live, const Node& node);
        /// True when a component of @p live took over a run state
        [[nodiscard]] static bool ApplyRunStates(SceneNode& live, const Node& node);

        Vector<KeptScene> _scenes;
        PoolString _activeScene;
    };

}  // namespace BECore

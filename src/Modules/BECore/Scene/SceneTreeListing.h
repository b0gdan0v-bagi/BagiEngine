#pragma once

#include <BECore/Scene/SceneControlAnswers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>

namespace BECore {

    class SceneNode;

    /**
     * @brief The nodes of a subtree as `scene_tree` and `scene_find` list them: depth first, a parent before its children, each with its path and id
     *
     * With a filter only the nodes it accepts are listed, though the walk still goes below one it refuses. The limit counts listed nodes; `truncated`
     * says a node that would have been listed was left out (the limit, or a path past `SceneNodePathLimits`).
     */
    class SceneTreeListing {
    public:
        using Filter = FunctionRef<bool(const SceneNode&)>;

        /// A @p filter lambda has to outlive the listing
        SceneTreeListing(SceneTreeAnswer& answer, size_t limit, Optional<Filter> filter = {}) : _answer(answer), _limit(limit), _filter(filter) {}

        /// Lists the children of @p node and what is below them, a path continuing @p node's own, which @p separate says is not empty
        void AddChildren(const SceneNode& node, size_t depth, bool separate);

        /// Lists @p start and its descendants
        void AddFrom(const SceneNode& start);

    private:
        void Add(const SceneNode& node, size_t depth);

        SceneTreeAnswer& _answer;
        const size_t _limit;
        const Optional<Filter> _filter;
        String _path;
        /// The limit was reached by a listed node: nothing more is added
        bool _full = false;
    };

}  // namespace BECore

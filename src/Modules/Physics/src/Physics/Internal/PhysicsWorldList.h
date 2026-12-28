#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Logger/Logger.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Types/Types.h>
#include <EASTL/algorithm.h>
#include <Physics/Internal/PhysicsRules.h>

namespace BECore {

    /**
     * @brief The world components of one kind that a scene holds, in the order they registered: the first runs the world, the others wait
     */
    template <typename TComponent>
    class PhysicsWorldList {
    public:
        /// Logs one that has to wait, naming the scene @p sceneName
        void Add(TComponent& component, StringView sceneName) {
            if (!_components.empty()) {
                LOG_ERROR("Physics: the scene '{}' has a {} already ('{}'), so that of the node '{}' does nothing while it is there", sceneName, TComponent::GetStaticTypeName(),
                          PhysicsNodePath(_components.front()->GetNode()), PhysicsNodePath(component.GetNode()));
            }
            _components.push_back(&component);
        }

        /// True when the one that ran left, so what was built from its settings goes too
        [[nodiscard]] bool Remove(const TComponent& component) {
            const auto found = eastl::find(_components.begin(), _components.end(), &component);
            if (found == _components.end()) {
                return false;
            }
            const bool ran = found == _components.begin();
            _components.erase(found);
            return ran;
        }

        [[nodiscard]] bool IsEmpty() const {
            return _components.empty();
        }

        /// Null while the scene has none
        [[nodiscard]] TComponent* GetRunner() const {
            return _components.empty() ? nullptr : _components.front();
        }

        /// The finding of @p component where another one runs the world
        void ReportWaiting(const TComponent& component, ComponentProblems& problems) const {
            const TComponent* const runner = GetRunner();
            if (runner != nullptr && runner != &component) {
                const String first = PhysicsNodePath(runner->GetNode());
                problems.Add(ContentSeverity::Error, {}, Format("the scene has a {} already, on the node '{}', so this one does nothing", TComponent::GetStaticTypeName(), first));
            }
        }

    private:
        Vector<TComponent*> _components;
    };

}  // namespace BECore

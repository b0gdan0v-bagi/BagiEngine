#include "BindingsControl.h"

#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsControlAnswers.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Generated/BindingsControlAnswers.gen.hpp>

namespace BECore {

    namespace {

        BindingsSetAnswer DescribeSet(const SceneNode& node, const BindingsComponent& component) {
            BindingsSetAnswer set;
            AppendSceneNodePath(set.node, node);
            const BindingRunner* runner = component.GetRunner();
            if (runner == nullptr) {
                const StringView named = component._document.ToStringView();
                set.document.assign(named.data(), named.size());
                return set;
            }
            const LinkedBindings& linked = runner->Bindings();
            set.document = linked.documentName;
            set.loaded = true;
            set.bindings.reserve(linked.bindings.size());
            for (size_t i = 0; i < linked.bindings.size(); ++i) {
                BindingsBindingAnswer binding;
                if (!linked.bindings[i].id.Empty()) {
                    binding.id = linked.bindings[i].id;
                }
                binding.calls = runner->Counts(i).calls;
                binding.skips = runner->Counts(i).skips;
                set.bindings.push_back(binding);
            }
            set.machines.reserve(linked.machines.size());
            for (size_t i = 0; i < linked.machines.size(); ++i) {
                const BindingMachineStatus status = runner->MachineStatus(i);
                BindingsMachineAnswer machine;
                machine.id = linked.machines[i].id;
                machine.started = status.started;
                if (status.started) {
                    machine.state = status.state;
                }
                machine.transitions = status.transitions;
                machine.ignored = status.ignored;
                set.machines.push_back(machine);
            }
            return set;
        }

        void CollectSets(const SceneNode& node, BindingsStateAnswer& answer) {
            for (const auto& component : node.GetComponents()) {
                if (const BindingsComponent* bindings = component->Cast<BindingsComponent>()) {
                    answer.sets.push_back(DescribeSet(node, *bindings));
                }
            }
            for (const auto& child : node.GetChildren()) {
                CollectSets(*child, answer);
            }
        }

        void HandleState(ControlCall& call) {
            BindingsStateAnswer answer;
            const SceneManager* scenes = CoreManager::FindSceneManager();
            if (Scene* scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr) {
                CollectSets(scene->GetRootNode(), answer);
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterBindingsControl(ControlService& service) {
        service.RegisterHandler("bindings_state", HandleState);
        service.DescribeMethod("bindings_state", {"What every BindingsComponent of the active scene runs: the current state of each state machine and the calls of each binding", {}, /*quiet=*/true});
    }

}  // namespace BECore

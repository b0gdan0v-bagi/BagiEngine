#include "PhysicsWalkControl.h"

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/Time.h>
#include <Generated/PhysicsWalkControl.gen.hpp>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr double kDefaultTimeoutSeconds = 30.0;
        /// An MCP client gives up on a call after about this long
        constexpr double kMaxTimeoutSeconds = 60.0;
        /// Game time between two searches for a target that moves: a search that finds nothing is long
        constexpr double kRewalkSeconds = 0.5;

        struct WalkToNames {
            static constexpr auto node = "node"_intern;
            static constexpr auto target = "target"_intern;
            static constexpr auto to = "to"_intern;
            static constexpr auto speed = "speed"_intern;
            static constexpr auto reach = "reach"_intern;
            static constexpr auto timeout = "timeout"_intern;
            static constexpr auto interrupted = "interrupted"_intern;
        };

        struct WalkErrors {
            static constexpr StringView kNotWalker = "not_walker";
            static constexpr StringView kNoPath = "no_path";
            static constexpr StringView kStuck = "walk_stuck";
            static constexpr StringView kTimeout = "walk_timeout";
        };

        struct WalkToRequest {
            SceneNodeRef node;
            Optional<SceneNodeRef> target;
            Vec3 to;
            CharacterWalkOptions options;
            double timeout = kDefaultTimeoutSeconds;
        };

        struct WalkToState {
            PoolString scene;
            uint64_t walker = 0;
            Optional<uint64_t> targetNode;
            Vec3 target;  // where the target is, or was last
            CharacterWalkOptions options;
            uint32_t serial = 0;  // of the walk this call began
            double timeout = kDefaultTimeoutSeconds;
            double seconds = 0.0;      // of game time since the call
            double walkSeconds = 0.0;  // since the walk began
            uint32_t frames = 0;
        };

        /// What the call still finds in the scene it began in, looked up anew each frame: the game may remove any of it in between
        struct Found {
            const SceneNode* walker = nullptr;
            IntrusivePtr<CharacterControllerComponent> controller;
            Optional<Vec3> target;  // of the target node; none for a point and for a node that is gone
            bool active = false;    // the scene is the active one, and is played
        };

        Optional<Vec3> FindPlace(const SceneNode& node) {
            const TransformComponent* const transform = node.FindTransform();
            if (transform == nullptr) {
                return {};
            }
            const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
            if (!above) {
                return {};
            }
            return ToVec3(ComposePose3D(ReadBodyInputs3D(*transform, *above)).position);
        }

        Found Find(const WalkToState& state) {
            Found found;
            SceneManager* const scenes = CoreManager::FindSceneManager();
            Scene* const scene = scenes != nullptr ? scenes->GetSceneByName(state.scene) : nullptr;
            if (scene == nullptr) {
                return found;
            }
            found.active = scene == scenes->GetActiveScene() && !CoreManager::GetPlaySession().IsEditing();
            if (state.targetNode) {
                const SceneNode* const target = FindNodeByRuntimeId(scene->GetRootNode(), *state.targetNode);
                found.target = target != nullptr ? FindPlace(*target) : Optional<Vec3>{};
            }
            if (const SceneNode* const walker = FindNodeByRuntimeId(scene->GetRootNode(), state.walker)) {
                found.walker = walker;
                found.controller = walker->GetComponent<CharacterControllerComponent>();
            }
            return found;
        }

        /// Ends the walk of this call, not one that a script began in its place
        void StopOwnWalk(const WalkToState& state, const Found& found) {
            if (!found.controller) {
                return;
            }
            const Optional<CharacterWalkProgress> walk = found.controller->FindWalk();
            if (walk && walk->serial == state.serial) {
                found.controller->StopWalk();
            }
        }

        /// Horizontally from the walker to where the target was last
        Optional<float> FindDistance(const WalkToState& state, const Found& found) {
            const Optional<Vec3> place = found.walker != nullptr ? FindPlace(*found.walker) : Optional<Vec3>{};
            return place ? Optional<float>(std::hypot(state.target.x - place->x, state.target.z - place->z)) : Optional<float>{};
        }

        void Answer(ControlCall& call, const WalkToState& state, const Found& found, bool arrived) {
            PhysicsWalkToAnswer answer;
            static_cast<ControlClock&>(answer) = ControlClock::Read();
            answer.arrived = arrived;
            answer.frames = state.frames;
            answer.seconds = state.seconds;
            if (!arrived) {
                answer.reason = WalkToNames::interrupted;
            }
            if (found.walker != nullptr) {
                answer.position = FindPlace(*found.walker);
            }
            answer.distance = FindDistance(state, found);
            call.ReplyObject(answer);
        }

        ControlError ToError(const CharacterWalkRefusal& refusal) {
            switch (refusal.reason) {
                case CharacterWalkRefusalReason::NoCharacter:
                    return MakeControlError(WalkErrors::kNotWalker,
                                            "the node has no character yet: the first step of the physics makes it, so `step` first (`content_validate` says why a controller is refused)");
                case CharacterWalkRefusalReason::BadOptions:
                    return MakeControlError(ControlErrors::kInvalidParams, "'speed' or 'reach' is larger than a walk takes");
                case CharacterWalkRefusalReason::NoPath:
                    break;
            }
            if (!refusal.nearest) {
                return MakeControlError(WalkErrors::kNoPath, "there is no path: there is no ground under the walker, or the target is too far away");
            }
            return MakeControlError(
                WalkErrors::kNoPath,
                Format("there is no path: the search came within {:.2f} of the target; raise 'reach' when it stands inside something, or give a point that can be walked to as 'to'",
                       *refusal.nearest));
        }

        /// Walks to where the target is now
        std::expected<void, ControlError> Walk(WalkToState& state, CharacterControllerComponent& controller) {
            const auto started = controller.StartWalk(state.target, state.options);
            if (!started) {
                return std::unexpected(ToError(started.error()));
            }
            state.serial = started->serial;
            state.walkSeconds = 0.0;
            return {};
        }

        void AdvanceWalkTo(ControlService& service, ControlCall& call, UniquePtr<WalkToState> state);

        /// After a frame: answers once the walk is over, else waits for one more
        void ContinueWalkTo(ControlService& service, ControlCall& call, UniquePtr<WalkToState> state) {
            const Found found = Find(*state);
            const Optional<CharacterWalkProgress> walk = found.controller ? found.controller->FindWalk() : Optional<CharacterWalkProgress>{};
            const bool lost = state->targetNode && !found.target;
            if (!found.active || lost || !walk || walk->serial != state->serial || walk->state == CharacterWalkState::Idle) {
                StopOwnWalk(*state, found);
                Answer(call, *state, found, false);
                return;
            }

            // A point is read back from the walk, which an origin shift of the scene moves
            state->target = found.target.value_or(walk->target);
            const bool moved = (state->target - walk->target).Length() > walk->reach;
            if (moved) {
                if (state->walkSeconds >= kRewalkSeconds) {
                    if (const auto walked = Walk(*state, *found.controller); !walked) {
                        call.Fail(walked.error());
                        return;
                    }
                }
            } else if (walk->state == CharacterWalkState::Arrived) {
                Answer(call, *state, found, true);
                return;
            } else if (walk->state == CharacterWalkState::Stuck) {
                const float distance = FindDistance(*state, found).value_or(0.0f);
                found.controller->StopWalk();
                call.Fail(WalkErrors::kStuck, Format("the walker could not get on and found no other way: it stands {:.2f} from the target", distance));
                return;
            }

            // The count of frames ends a wait in which game time stands
            if (state->seconds >= state->timeout || state->frames >= kMaxStepFrames) {
                const float distance = FindDistance(*state, found).value_or(0.0f);
                found.controller->StopWalk();
                call.Fail(WalkErrors::kTimeout,
                          Format("the walker did not arrive in {:.1f} seconds of game time and is {:.2f} from the target: call walk_to again to go on", state->seconds, distance));
                return;
            }
            AdvanceWalkTo(service, call, std::move(state));
        }

        void AdvanceWalkTo(ControlService& service, ControlCall& call, UniquePtr<WalkToState> state) {
            service.DeferSteppedFrames(call, 1, kDefaultStepSeconds, [&service, state = std::move(state)](ControlCall& again) mutable {
                const double passed = CoreManager::GetTime().GetDeltaTime();
                ++state->frames;
                state->seconds += passed;
                state->walkSeconds += passed;
                ContinueWalkTo(service, again, std::move(state));
            });
        }

        std::unexpected<ControlError> BadParams(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// A member that may be left out, a number of 0 or more
        std::expected<float, ControlError> ReadAmount(JsonView params, PoolString key) {
            if (!FindParam(params, key.ToStringView())) {
                return 0.0f;
            }
            const Optional<double> value = GetParamNumber(params, key.ToStringView());
            if (!value || *value < 0.0) {
                return BadParams(Format("'{}' has to be a number of 0 or more", key.ToStringView()));
            }
            return static_cast<float>(*value);
        }

        std::expected<Vec3, ControlError> ReadPoint(JsonView point) {
            const Optional<double> x = GetParamNumber(point, "x");
            const Optional<double> y = GetParamNumber(point, "y");
            const Optional<double> z = GetParamNumber(point, "z");
            if (!x || !y || !z) {
                return BadParams("'to' has to be a point {x, y, z} of numbers");
            }
            return Vec3{static_cast<float>(*x), static_cast<float>(*y), static_cast<float>(*z)};
        }

        std::expected<WalkToRequest, ControlError> ReadRequest(JsonView params) {
            const Array<StringView, 6> names = {WalkToNames::node.View(),  WalkToNames::target.View(), WalkToNames::to.View(),
                                                WalkToNames::speed.View(), WalkToNames::reach.View(),  WalkToNames::timeout.View()};
            if (auto unknown = CheckParamNames(params, "walk_to", names)) {
                return std::unexpected(std::move(*unknown));
            }
            WalkToRequest request;
            auto node = RequireParamNode(params, WalkToNames::node.View());
            if (!node) {
                return std::unexpected(std::move(node.error()));
            }
            request.node = std::move(*node);

            const Optional<JsonView> to = FindParam(params, WalkToNames::to.View());
            if (FindParam(params, WalkToNames::target.View()).has_value() == to.has_value()) {
                return BadParams("give either 'target', a node, or 'to', a point");
            }
            if (to) {
                const auto point = ReadPoint(*to);
                if (!point) {
                    return std::unexpected(point.error());
                }
                request.to = *point;
            } else {
                auto target = RequireParamNode(params, WalkToNames::target.View());
                if (!target) {
                    return std::unexpected(std::move(target.error()));
                }
                request.target = std::move(*target);
            }

            const auto speed = ReadAmount(params, WalkToNames::speed);
            if (!speed) {
                return std::unexpected(speed.error());
            }
            const auto reach = ReadAmount(params, WalkToNames::reach);
            if (!reach) {
                return std::unexpected(reach.error());
            }
            request.options.speed = *speed;
            request.options.reach = *reach;

            if (FindParam(params, WalkToNames::timeout.View())) {
                const Optional<double> timeout = GetParamNumber(params, WalkToNames::timeout.View());
                if (!timeout || *timeout <= 0.0 || *timeout > kMaxTimeoutSeconds) {
                    return BadParams(Format("'timeout' has to be seconds of game time, above 0 and at most {:.0f}", kMaxTimeoutSeconds));
                }
                request.timeout = *timeout;
            }
            return request;
        }

        /// Begins the walk and reports the walker as touched
        std::expected<UniquePtr<WalkToState>, ControlError> Start(ControlService& service, WalkToRequest request) {
            if (CoreManager::GetPlaySession().IsEditing()) {
                return std::unexpected(MakeControlError(ControlErrors::kNoActiveApp, "no app runs while the scenes are edited, so nothing walks: call 'play' first"));
            }
            SceneManager* const scenes = CoreManager::FindSceneManager();
            Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
            if (scene == nullptr) {
                return std::unexpected(MakeControlError(SceneControlErrors::kNoScene, "there is no active scene"));
            }

            const auto walker = RequireSceneNode(*scene, std::move(request.node), WalkToNames::node.View());
            if (!walker) {
                return std::unexpected(walker.error());
            }
            const IntrusivePtr<CharacterControllerComponent> controller = walker->node->GetComponent<CharacterControllerComponent>();
            if (!controller) {
                return std::unexpected(MakeControlError(WalkErrors::kNotWalker, Format("node '{}' has no CharacterControllerComponent", ShownClientText(walker->path))));
            }

            auto state = MakeUnique<WalkToState>();
            state->scene = scene->GetName();
            state->walker = walker->id;
            state->options = request.options;
            state->timeout = request.timeout;
            state->target = request.to;
            if (request.target) {
                const auto target = RequireSceneNode(*scene, std::move(*request.target), WalkToNames::target.View());
                if (!target) {
                    return std::unexpected(target.error());
                }
                const Optional<Vec3> place = FindPlace(*target->node);
                if (!place) {
                    return BadParams(Format("'target': node '{}' has no place a walk could lead to", ShownClientText(target->path)));
                }
                state->targetNode = target->id;
                state->target = *place;
            }

            if (const auto walked = Walk(*state, *controller); !walked) {
                return std::unexpected(walked.error());
            }
            ReportNodeTouched(service, *walker->node, CharacterControllerComponent::GetStaticTypeName());
            return state;
        }

        void HandleWalkTo(ControlService& service, ControlCall& call) {
            auto request = ReadRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            auto state = Start(service, std::move(*request));
            if (!state) {
                call.Fail(state.error());
                return;
            }
            AdvanceWalkTo(service, call, std::move(*state));
        }

    }  // namespace

    void RegisterPhysicsWalkControl(ControlService& service) {
        service.RegisterHandler("walk_to", [&service](ControlCall& call) { HandleWalkTo(service, call); });

        service.DescribeMethod("walk_to",
                               {.summary = "Walks a character during a play and answers when it arrives, running the frames itself. Fails with not_walker, no_path, walk_stuck or walk_timeout",
                                .params = {{"node", "any", true, "The walker, a node with a character controller: its path (a string) or id (an integer)"},
                                           {"target", "any", false, "The node to walk to, a path or an id; give this or 'to'"},
                                           {"to", "object", false, "The point {x, y, z} to walk to; give this or 'target'"},
                                           {"speed", "number", false, "Scene units a second; 0 is 4 m/s"},
                                           {"reach", "number", false, "How near ends the walk, horizontally; 0 is the walker's radius and half a metre"},
                                           {"timeout", "number", false, "Seconds of game time, at most 60; 30 by default"}},
                                .movesApp = true});
    }

}  // namespace BECore

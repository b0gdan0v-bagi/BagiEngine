#include "PhysicsDebugControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <Physics/PhysicsDebugDraw.h>

namespace BECore {

    namespace {

        /// A param of the method and the option it sets
        struct DebugDrawParam {
            const char* name;
            bool PhysicsDebugDrawOptions::* option;
            const char* summary;
        };

        constexpr DebugDrawParam kParams[] = {
            {"enabled", &PhysicsDebugDrawOptions::enabled, "draws the physics of the active scene over it"},
            {"shapes", &PhysicsDebugDrawOptions::shapes, "outlines of the shapes"},
            {"bounds", &PhysicsDebugDrawOptions::bounds, "boxes of the broad phase"},
            {"contacts", &PhysicsDebugDrawOptions::contacts, "contact points and normals"},
            {"joints", &PhysicsDebugDrawOptions::joints, "joints"},
        };

        void HandleDebugDraw(ControlCall& call) {
            PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
            PhysicsDebugDrawOptions wanted = options;
            for (const DebugDrawParam& param : kParams) {
                if (!FindParam(call.Params(), param.name)) {
                    continue;
                }
                const auto value = GetParamBool(call.Params(), param.name);
                if (!value) {
                    call.Fail(ControlErrors::kInvalidParams, "'{}' has to be a boolean"_format(param.name));
                    return;
                }
                wanted.*param.option = *value;
            }
            options = wanted;
            call.ReplyObject(options);
        }

    }  // namespace

    void RegisterPhysicsDebugControl(ControlService& service) {
        service.RegisterHandler("physics_debug_draw", HandleDebugDraw);

        ControlMethodInfo info{"Reads or sets what the physics debug draw shows over the scene", {}};
        for (const DebugDrawParam& param : kParams) {
            info.params.push_back({param.name, "boolean", false, param.summary});
        }
        service.DescribeMethod("physics_debug_draw", std::move(info));
    }

}  // namespace BECore

#include "ScriptControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <EASTL/sort.h>
#include <LuauHost/ScriptSystem.h>

namespace BECore {

    namespace {

        constexpr StringView kUnknownScript = "unknown_script";

        /// One path of the answer: each scene that plays it has a class of its own
        struct ReloadedScript {
            StringView path;
            StringView error;
            bool swapped = false;
        };

        void HandleReload(ControlCall& call) {
            Optional<String> path;
            if (FindParam(call.Params(), "path")) {
                path = GetParamString(call.Params(), "path");
                if (!path) {
                    call.Fail(ControlErrors::kInvalidParams, "'path' has to be a virtual path of a script");
                    return;
                }
            }

            // Taken before any chunk runs: one may unload a scene. The answer's views are of what these hold
            Vector<IntrusivePtr<ScriptClass>> classes;
            if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
                for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                    if (ScriptSystem* const system = scene->FindSystem<ScriptSystem>()) {
                        system->GetRuntime().CollectClasses(classes, path ? Optional<StringView>(StringView(*path)) : Optional<StringView>());
                    }
                }
            }
            if (path && classes.empty()) {
                call.Fail(kUnknownScript, Format("no scene runs the script '{}'", ShownClientText(*path)));
                return;
            }
            eastl::sort(classes.begin(), classes.end(), [](const IntrusivePtr<ScriptClass>& a, const IntrusivePtr<ScriptClass>& b) { return a->GetPath() < b->GetPath(); });

            Vector<ReloadedScript> scripts;
            for (const IntrusivePtr<ScriptClass>& scriptClass : classes) {
                const bool swapped = scriptClass->GetRuntime().Reload(*scriptClass) == ScriptReadResult::Swapped;
                if (scripts.empty() || scripts.back().path != StringView(scriptClass->GetPath())) {
                    scripts.push_back({.path = scriptClass->GetPath()});
                }
                ReloadedScript& script = scripts.back();
                script.swapped = script.swapped || swapped;
                if (script.error.empty()) {
                    script.error = scriptClass->GetReadError();
                }
            }

            call.Reply([&scripts](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("scripts");
                writer.BeginArray();
                for (const ReloadedScript& script : scripts) {
                    writer.BeginObject();
                    writer.Member("path", script.path);
                    writer.Member("swapped", script.swapped);
                    if (!script.error.empty()) {
                        writer.Member("error", script.error);
                    }
                    writer.EndObject();
                }
                writer.EndArray();
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterScriptControl(ControlService& service) {
        service.RegisterHandler("script_reload", HandleReload);

        service.DescribeMethod("script_reload", {"Reads the changed script files again and replaces the running code; answers per script whether it was swapped and why it could not be",
                                                 {{"path", "string", false, "The virtual path of one script; every script of every scene when omitted"}}});
    }

}  // namespace BECore

#include "ScriptControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <EASTL/sort.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptLog.h>
#include <LuauHost/ScriptSystem.h>

namespace BECore {

    namespace {

        constexpr StringView kUnknownScript = "unknown_script";
        constexpr StringView kWriteFailed = "write_failed";

        /// A client writes scripts and no other file of a game
        constexpr StringView kScriptFolder = "assets/";
        constexpr StringView kScriptExtension = ".luau";

        constexpr size_t kMaxScriptPathBytes = 256;
        constexpr size_t kMaxScriptBytes = 64 * 1024;

        /// One path of the answer: each scene that plays it has a class of its own
        struct ReloadedScript {
            StringView path;
            StringView error;
            bool swapped = false;
        };

        struct ReloadedScripts {
            /// What the views of `scripts` point into
            Vector<IntrusivePtr<ScriptClass>> classes;
            Vector<ReloadedScript> scripts;
        };

        /// Reads again the files of the classes the scenes hold, of @p path only when one is given; one entry per path, sorted
        ReloadedScripts ReloadScripts(Optional<StringView> path) {
            ReloadedScripts reloaded;
            // Taken before any chunk runs: one may unload a scene
            if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
                for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                    if (ScriptSystem* const system = scene->FindSystem<ScriptSystem>()) {
                        system->GetRuntime().CollectClasses(reloaded.classes, path);
                    }
                }
            }
            eastl::sort(reloaded.classes.begin(), reloaded.classes.end(), [](const IntrusivePtr<ScriptClass>& a, const IntrusivePtr<ScriptClass>& b) { return a->GetPath() < b->GetPath(); });

            for (const IntrusivePtr<ScriptClass>& scriptClass : reloaded.classes) {
                const bool swapped = scriptClass->GetRuntime().Reload(*scriptClass) == ScriptReadResult::Swapped;
                if (reloaded.scripts.empty() || reloaded.scripts.back().path != StringView(scriptClass->GetPath())) {
                    reloaded.scripts.push_back({.path = scriptClass->GetPath()});
                }
                ReloadedScript& script = reloaded.scripts.back();
                script.swapped = script.swapped || swapped;
                if (script.error.empty()) {
                    script.error = scriptClass->GetReadError();
                }
            }
            return reloaded;
        }

        void HandleReload(ControlCall& call) {
            Optional<String> path;
            if (FindParam(call.Params(), "path")) {
                path = GetParamString(call.Params(), "path");
                if (!path) {
                    call.Fail(ControlErrors::kInvalidParams, "'path' has to be a virtual path of a script");
                    return;
                }
            }

            const ReloadedScripts reloaded = ReloadScripts(path ? Optional<StringView>(StringView(*path)) : Optional<StringView>());
            if (path && reloaded.scripts.empty()) {
                call.Fail(kUnknownScript, Format("no scene runs the script '{}'", ShownClientText(*path)));
                return;
            }

            call.Reply([&reloaded](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("scripts");
                writer.BeginArray();
                for (const ReloadedScript& script : reloaded.scripts) {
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

        /// The `path` of a read or a write
        std::expected<String, ControlError> ReadScriptPath(JsonView params) {
            auto path = RequireParamString(params, "path");
            if (!path) {
                return path;
            }
            const StringView text(*path);
            // No backslash: on POSIX it is part of a name, which `script_list` would show as a separator
            if (text.size() > kMaxScriptPathBytes || !text.starts_with(kScriptFolder) || !text.ends_with(kScriptExtension) || text.find('\\') != StringView::npos || !IsConfinedVirtualPath(text)) {
                return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("'path' has to be '{}...{}' of at most {} bytes with no '..', not '{}'", kScriptFolder,
                                                                                                  kScriptExtension, kMaxScriptPathBytes, ShownClientText(text))});
            }
            return path;
        }

        void HandleList(ControlCall& call, const FileSystem& files) {
            const Vector<PoolString> scripts = files.EnumerateFiles(MountPoints::assets, Span<const StringView>(&kScriptExtension, 1));
            call.Reply([&scripts](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("scripts");
                writer.BeginArray();
                for (const PoolString& script : scripts) {
                    writer.Value(script);
                }
                writer.EndArray();
                writer.EndObject();
            });
        }

        void HandleRead(ControlCall& call, const FileSystem& files) {
            const auto path = ReadScriptPath(call.Params());
            if (!path) {
                call.Fail(path.error());
                return;
            }
            const Path file = files.ResolvePath(*path);
            if (file.Empty()) {
                call.Fail(kUnknownScript, Format("there is no script file '{}'", *path));
                return;
            }
            const auto text = ReadTextFile(file.View());
            if (!text) {
                call.Fail(kUnknownScript, Format("{}: {}", *path, text.error()));
                return;
            }
            call.Reply([&path, &text](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("path", StringView(*path));
                writer.Member("text", StringView(*text));
                writer.EndObject();
            });
        }

        void HandleWrite(ControlCall& call, const FileSystem& files) {
            const auto path = ReadScriptPath(call.Params());
            if (!path) {
                call.Fail(path.error());
                return;
            }
            const auto text = GetParamString(call.Params(), "text");
            if (!text || text->size() > kMaxScriptBytes) {
                call.Fail(ControlErrors::kInvalidParams, Format("'text' has to be a string of at most {} bytes", kMaxScriptBytes));
                return;
            }

            const Path existing = files.ResolvePath(*path);
            const Path target = existing.Empty() ? files.PathInTopLayer(*path) : files.WriteTarget(existing);
            if (target.Empty()) {
                call.Fail(kWriteFailed, Format("{}: no content folder takes a new file", *path));
                return;
            }
            if (const auto written = WriteFileAtomically(target.View(), StringView(*text)); !written) {
                call.Fail(kWriteFailed, written.error());
                return;
            }

            const Optional<String> syntaxError = LuauVm::CheckSyntax(*path, *text);
            const ReloadedScripts reloaded = ReloadScripts(StringView(*path));
            const ReloadedScript script = reloaded.scripts.empty() ? ReloadedScript{} : reloaded.scripts.front();
            // A text that compiles may still fail when the chunk of a held class runs
            const StringView error = syntaxError ? StringView(*syntaxError) : script.error;

            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("created", existing.Empty());
                if (!error.empty()) {
                    writer.Member("error", error);
                }
                writer.Member("file", target.View());
                writer.Member("path", StringView(*path));
                writer.Member("swapped", script.swapped);
                writer.EndObject();
            });
        }

        StringView ScriptLevelName(LogLevel level) {
            switch (level) {
                case LogLevel::Debug:
                    return "debug";
                case LogLevel::Info:
                    return "info";
                case LogLevel::Warning:
                    return "warning";
                case LogLevel::Error:
                    return "error";
                default:
                    return "fatal";
            }
        }

        void HandleLog(ControlCall& call, const ScriptLog& log) {
            int64_t mark = 0;
            if (FindParam(call.Params(), "mark")) {
                const auto given = GetParamInt(call.Params(), "mark");
                if (!given || *given < 0) {
                    call.Fail(ControlErrors::kInvalidParams, "'mark' has to be an integer, 0 or more (the 'next' of an earlier answer)");
                    return;
                }
                mark = *given;
            }

            LogEvent::Flush();
            const LogHistory& history = log.History();
            const uint64_t next = history.GetNextSequence();
            // The sequences kept are consecutive and start at 1
            const uint64_t oldest = next - history.Size();
            const uint64_t wanted = std::max<uint64_t>(static_cast<uint64_t>(mark), 1);

            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("dropped", wanted < oldest ? oldest - wanted : uint64_t{0});
                writer.Key("lines");
                writer.BeginArray();
                for (uint64_t sequence = std::max(wanted, oldest); sequence < next; ++sequence) {
                    const LogRecord& record = history.At(static_cast<size_t>(sequence - oldest));
                    writer.BeginObject();
                    writer.Member("level", ScriptLevelName(record.level));
                    writer.Member("message", StringView(record.message));
                    writer.Member("sequence", record.sequence);
                    writer.EndObject();
                }
                writer.EndArray();
                writer.Member("next", next);
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterScriptControl(ControlService& service, FileSystem& files) {
        service.RegisterHandler("script_list", [&files](ControlCall& call) { HandleList(call, files); });
        service.RegisterHandler("script_read", [&files](ControlCall& call) { HandleRead(call, files); });
        service.RegisterHandler("script_write", [&files](ControlCall& call) { HandleWrite(call, files); });
        service.RegisterHandler("script_reload", HandleReload);
        // The handler owns the log: it listens as long as the method is registered
        service.RegisterHandler("script_log", [log = New<ScriptLog>()](ControlCall& call) { HandleLog(call, *log); });

        service.DescribeMethod("script_list", {"Lists the script files under assets/ as virtual paths", {}, /*quiet=*/true});
        service.DescribeMethod("script_read", {"Answers the text of a script file", {{"path", "string", true, "The virtual path of the script, assets/...luau"}}, /*quiet=*/true});
        service.DescribeMethod("script_write", {"Writes a script file to disk (no undo), reloads it where it runs; answers whether it was created and swapped, and why it does not compile",
                                                {{"path", "string", true, "The virtual path of the script, assets/...luau"},
                                                 {"text", "string", true, Format("The whole text of the file, at most {} bytes", kMaxScriptBytes)}}});
        service.DescribeMethod("script_reload", {"Reads the changed script files again and replaces the running code; answers per script whether it was swapped and why it could not be",
                                                 {{"path", "string", false, "The virtual path of one script; every script of every scene when omitted"}}});
        service.DescribeMethod("script_log", {"The lines scripts printed and their errors since a mark",
                                              {{"mark", "integer", false, "The 'next' of an earlier answer; every kept line when omitted"}},
                                              /*quiet=*/true});
    }

    void RegisterScriptControl(ControlService& service) {
        RegisterScriptControl(service, CoreManager::GetFileSystem());
    }

}  // namespace BECore

#include "ScriptControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlLog.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Control/SchemaExport.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Profiler/ProfilerClock.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptComponent.h>
#include <LuauHost/ScriptDeclarations.h>
#include <LuauHost/ScriptGuide.h>
#include <LuauHost/ScriptLog.h>
#include <LuauHost/ScriptProfiler.h>
#include <LuauHost/ScriptState.h>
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
        /// The warnings of one script past these are only counted: the copies a game spawned each hold the same stale value
        constexpr size_t kMaxScriptWarnings = 32;

        /// The rows of each list of a `script_profile` answer
        constexpr int64_t kDefaultProfileRows = 30;
        constexpr int64_t kMaxProfileRows = 1000;

        /// One path of the answer: each scene that plays it has a class of its own
        struct ReloadedScript {
            StringView path;
            StringView error;
            /// The declaration problems of the file, then the stored values on the nodes of this script that its declarations leave unused
            Vector<String> warnings;
            size_t omittedWarnings = 0;
            bool swapped = false;
        };

        /// A file some ScriptComponent names that no class holds yet, with what reading it gave
        struct UnstartedScript {
            String path;
            String error;
        };

        struct ReloadedScripts {
            /// What the views of `scripts` point into
            Vector<IntrusivePtr<ScriptClass>> classes;
            Vector<UnstartedScript> unstarted;
            Vector<ReloadedScript> scripts;
        };

        void CollectAttachedPaths(const SceneNode& node, Vector<String>& paths) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (const ScriptComponent* const script = AsScript(*component); script != nullptr && !script->_script.empty()) {
                    paths.push_back(script->_script);
                }
            }
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                CollectAttachedPaths(*child, paths);
            }
        }

        /// The files the components of the loaded scenes name, once each, which no class holds: nothing runs while a scene is edited, so the error is read here
        void CollectUnstarted(const SceneManager& scenes, const Vector<IntrusivePtr<ScriptClass>>& classes, Optional<StringView> path, Vector<UnstartedScript>& out) {
            Vector<String> attached;
            for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
                CollectAttachedPaths(scene->GetRootNode(), attached);
            }
            eastl::sort(attached.begin(), attached.end());
            attached.erase(eastl::unique(attached.begin(), attached.end()), attached.end());

            for (String& file : attached) {
                const StringView name(file);
                const auto held = [name](const IntrusivePtr<ScriptClass>& scriptClass) { return StringView(scriptClass->GetPath()) == name; };
                if ((path && name != *path) || eastl::any_of(classes.begin(), classes.end(), held)) {
                    continue;
                }
                UnstartedScript script{.path = eastl::move(file)};
                // Said as `content_validate` says it (ScriptComponent::ReportProblems)
                if (const auto source = ReadScriptSource(script.path); !source) {
                    script.error = source.error();
                } else if (const Optional<String> syntaxError = LuauVm::CheckSyntax(script.path, *source)) {
                    script.error = *syntaxError;
                }
                out.push_back(eastl::move(script));
            }
        }

        void AddWarning(ReloadedScript& script, String warning) {
            if (script.warnings.size() < kMaxScriptWarnings) {
                script.warnings.push_back(std::move(warning));
            } else {
                ++script.omittedWarnings;
            }
        }

        /// A bad declaration has no stored value to be told by
        void AddDeclarationProblems(ReloadedScript& script, const Vector<ScriptFieldProblem>& problems) {
            for (const ScriptFieldProblem& problem : problems) {
                AddWarning(script, FormatScriptFieldProblem(problem));
            }
        }

        /// Gives the row of the file of @p script the values of its own that no declared field reads
        void CollectWarningsOf(const ScriptComponent& script, const SceneNode& node, StringView scene, Vector<ReloadedScript>& scripts) {
            const StringView path(script._script);
            const auto row = eastl::lower_bound(scripts.begin(), scripts.end(), path, [](const ReloadedScript& a, StringView b) { return a.path < b; });
            if (row == scripts.end() || row->path != path || !row->error.empty()) {
                return;
            }
            String nodePath;
            AppendSceneNodePath(nodePath, node);
            script._values.ForEachUnused([&](StringView line) { AddWarning(*row, "scene '{}', node '{}': {}"_format(scene, nodePath, line)); });
        }

        /// Gives the rows their warnings from @p node and what is below it; @p scripts is sorted by path. A row with an error gets none: its text is not in force
        void CollectWarnings(const SceneNode& node, StringView scene, Vector<ReloadedScript>& scripts) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (const ScriptComponent* const script = AsScript(*component)) {
                    CollectWarningsOf(*script, node, scene, scripts);
                }
            }
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                CollectWarnings(*child, scene, scripts);
            }
        }

        void WriteWarnings(JsonWriter& writer, const ReloadedScript& script) {
            if (script.warnings.empty()) {
                return;
            }
            writer.Key("warnings");
            writer.BeginArray();
            for (const String& warning : script.warnings) {
                writer.Value(StringView(warning));
            }
            if (script.omittedWarnings != 0) {
                const String omitted = "{} more"_format(script.omittedWarnings);
                writer.Value(StringView(omitted));
            }
            writer.EndArray();
        }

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
                CollectUnstarted(*scenes, reloaded.classes, path, reloaded.unstarted);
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
            // `reloaded.unstarted` is complete, so these views stay put
            for (const UnstartedScript& script : reloaded.unstarted) {
                ScriptDeclarations::GetInstance().Refresh(StringView(script.path));
                reloaded.scripts.push_back({.path = script.path, .error = script.error});
            }
            eastl::sort(reloaded.scripts.begin(), reloaded.scripts.end(), [](const ReloadedScript& a, const ReloadedScript& b) { return a.path < b.path; });
            for (ReloadedScript& script : reloaded.scripts) {
                if (script.error.empty()) {
                    AddDeclarationProblems(script, ScriptDeclarations::GetInstance().Get(script.path)->GetProblems());
                }
            }
            // Asked again: a chunk that ran may have unloaded a scene
            if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
                for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                    CollectWarnings(scene->GetRootNode(), scene->GetName().ToStringView(), reloaded.scripts);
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
                call.Fail(kUnknownScript, Format("no scene holds the script '{}'", ShownClientText(*path)));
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
                    WriteWarnings(writer, script);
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

        bool IsInLayer(const Vector<Path>& layers, const Path& file) {
            return eastl::any_of(layers.begin(), layers.end(), [&file](const Path& layer) { return file.IsUnder(layer); });
        }

        /// The text of @p existing, the script @p path names, with its one occurrence of @p old replaced by @p piece
        std::expected<String, ControlError> ReplacePiece(const Path& existing, StringView path, StringView old, StringView piece) {
            if (existing.Empty()) {
                return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("there is no script file '{}' to change: write it whole, without 'old'", path)});
            }
            const auto source = ReadTextFile(existing.View());
            if (!source) {
                return std::unexpected(ControlError{String(kWriteFailed), Format("{}: {}", path, source.error())});
            }
            const StringView text(*source);
            size_t at = 0;
            size_t count = 0;
            // Overlapping places count too: the caller may have meant any of them
            for (size_t found = old.empty() ? StringView::npos : text.find(old); found != StringView::npos; found = text.find(old, found + 1)) {
                at = found;
                ++count;
            }
            if (count != 1) {
                return std::unexpected(ControlError{String(ControlErrors::kInvalidParams),
                                                    Format("'old' has to be a non-empty text that '{}' holds exactly once, it was found {} times; nothing is written", path, count)});
            }
            return Format("{}{}{}", text.substr(0, at), piece, text.substr(at + old.size()));
        }

        void HandleWrite(ControlCall& call, const FileSystem& files) {
            const auto path = ReadScriptPath(call.Params());
            if (!path) {
                call.Fail(path.error());
                return;
            }
            auto text = GetParamString(call.Params(), "text");
            if (!text || text->size() > kMaxScriptBytes) {
                call.Fail(ControlErrors::kInvalidParams, Format("'text' has to be a string of at most {} bytes", kMaxScriptBytes));
                return;
            }
            Optional<String> old;
            if (FindParam(call.Params(), "old")) {
                old = GetParamString(call.Params(), "old");
                if (!old) {
                    call.Fail(ControlErrors::kInvalidParams, "'old' has to be a string, or left out to write the whole file");
                    return;
                }
            }

            // ResolvePath also finds a file relative to a content root or to the current directory, and WriteTarget would leave the write there
            const Path found = files.ResolvePath(*path);
            const Path existing = IsInLayer(files.GetMountLayers(MountPoints::assets), found) ? found : Path{};
            if (old) {
                auto changed = ReplacePiece(existing, *path, *old, *text);
                if (!changed) {
                    call.Fail(changed.error());
                    return;
                }
                if (changed->size() > kMaxScriptBytes) {
                    call.Fail(ControlErrors::kInvalidParams, Format("the file would be {} bytes, at most {}; nothing is written", changed->size(), kMaxScriptBytes));
                    return;
                }
                *text = std::move(*changed);
            }
            const Path target = existing.Empty() ? files.PathInTopLayer(*path) : files.WriteTarget(existing);
            if (target.Empty()) {
                call.Fail(kWriteFailed, Format("{}: no content folder takes a new file", *path));
                return;
            }
            if (const auto written = WriteFileAtomically(target.View(), StringView(*text)); !written) {
                call.Fail(kWriteFailed, written.error());
                return;
            }
            NoteProjectFileWritten(files, target);

            const Optional<String> syntaxError = LuauVm::CheckSyntax(*path, *text);
            const ReloadedScripts reloaded = ReloadScripts(StringView(*path));
            ReloadedScript script = reloaded.scripts.empty() ? ReloadedScript{} : reloaded.scripts.front();
            // A file no node names has no row, and its declarations are checked all the same
            if (reloaded.scripts.empty() && !syntaxError) {
                AddDeclarationProblems(script, ParseScriptDeclarations(StringView(*text)).problems);
            }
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
                WriteWarnings(writer, script);
                writer.EndObject();
            });
        }

        void HandleGuide(ControlCall& call, const ControlService& service) {
            String type;
            if (FindParam(call.Params(), "type")) {
                const auto given = GetParamString(call.Params(), "type");
                if (!given) {
                    call.Fail(ControlErrors::kInvalidParams, "'type' has to be the name of a type, or left out for the index");
                    return;
                }
                type = *given;
            }

            const InputMap& input = CoreManager::GetInputMap();
            const auto text = MakeScriptGuide(MakeSchemaAnswer(TypeRegistry::GetInstance(), service.Roots()), type, input.GetActions(), input.GetAxes());
            if (!text) {
                call.Fail(text.error());
                return;
            }
            call.Reply([&text](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("text", StringView(*text));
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
            Optional<int64_t> mark;
            if (FindParam(call.Params(), "mark")) {
                mark = GetParamInt(call.Params(), "mark");
                if (!mark || *mark < 0) {
                    call.Fail(ControlErrors::kInvalidParams, "'mark' has to be an integer, 0 or more (the 'next' of an earlier answer)");
                    return;
                }
            }

            LogEvent::Flush();
            const LogHistory& history = log.History();
            const uint64_t next = history.GetNextSequence();
            // The sequences kept are consecutive and start at 1
            const uint64_t oldest = next - history.Size();
            const uint64_t wanted = std::max<uint64_t>(static_cast<uint64_t>(mark.value_or(0)), 1);
            uint64_t first = std::max(wanted, oldest);
            // A caller with a mark asked for that span; one without gets no more than `log_since` gives
            const bool truncated = !mark && next - first > ControlLog::kMaxLogSinceLines;
            if (truncated) {
                first = next - ControlLog::kMaxLogSinceLines;
            }

            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("dropped", wanted < oldest ? oldest - wanted : uint64_t{0});
                writer.Key("lines");
                writer.BeginArray();
                for (uint64_t sequence = first; sequence < next; ++sequence) {
                    const LogRecord& record = history.At(static_cast<size_t>(sequence - oldest));
                    writer.BeginObject();
                    writer.Member("level", ScriptLevelName(record.level));
                    writer.Member("message", StringView(record.message));
                    writer.Member("sequence", record.sequence);
                    writer.EndObject();
                }
                writer.EndArray();
                writer.Member("next", next);
                if (truncated) {
                    writer.Member("truncated", true);
                }
                writer.EndObject();
            });
        }

        /// A boolean member that may be left out
        std::expected<Optional<bool>, ControlError> ReadFlag(JsonView params, StringView key) {
            if (!FindParam(params, key)) {
                return Optional<bool>{};
            }
            const Optional<bool> value = GetParamBool(params, key);
            if (!value) {
                return std::unexpected(ControlError{String(ControlErrors::kInvalidParams), Format("'{}' has to be a boolean", key)});
            }
            return value;
        }

        double Milliseconds(uint64_t ticks) {
            return ProfilerClock::ToNanoseconds(ticks) / ProfilerClock::kNanosecondsPerMillisecond;
        }

        void WriteFunctions(JsonWriter& writer, const ScriptProfiler& profiler, size_t limit) {
            Vector<const ScriptFunctionProfile*> rows;
            for (const ScriptFunctionProfile& row : profiler.GetFunctions()) {
                rows.push_back(&row);
            }
            eastl::sort(rows.begin(), rows.end(), [](const ScriptFunctionProfile* a, const ScriptFunctionProfile* b) { return a->selfTicks > b->selfTicks; });
            rows.resize(std::min(rows.size(), limit));

            writer.BeginArray();
            for (const ScriptFunctionProfile* const row : rows) {
                writer.BeginObject();
                writer.Member("line", row->line);
                writer.Member("name", StringView(row->name));
                writer.Member("path", StringView(row->path));
                writer.Member("samples", row->samples);
                writer.Member("selfMs", Milliseconds(row->selfTicks));
                writer.EndObject();
            }
            writer.EndArray();
        }

        void WriteHooks(JsonWriter& writer, const ScriptProfiler& profiler, size_t limit) {
            Vector<const ScriptHookProfile*> rows;
            for (const UniquePtr<ScriptHookProfile>& row : profiler.GetHooks()) {
                if (row->calls != 0) {
                    rows.push_back(row.get());
                }
            }
            eastl::sort(rows.begin(), rows.end(), [](const ScriptHookProfile* a, const ScriptHookProfile* b) { return a->totalTicks > b->totalTicks; });
            rows.resize(std::min(rows.size(), limit));

            writer.BeginArray();
            for (const ScriptHookProfile* const row : rows) {
                writer.BeginObject();
                writer.Member("calls", row->calls);
                writer.Member("hook", row->hook);
                writer.Member("maxMs", Milliseconds(row->maxTicks));
                writer.Member("path", row->path);
                writer.Member("totalMs", Milliseconds(row->totalTicks));
                writer.EndObject();
            }
            writer.EndArray();
        }

        void HandleProfile(ControlCall& call) {
            const auto enable = ReadFlag(call.Params(), "enable");
            const auto reset = ReadFlag(call.Params(), "reset");
            if (!enable || !reset) {
                call.Fail(!enable ? enable.error() : reset.error());
                return;
            }
            int64_t limit = kDefaultProfileRows;
            if (FindParam(call.Params(), "limit")) {
                const auto given = GetParamInt(call.Params(), "limit");
                if (!given || *given < 1 || *given > kMaxProfileRows) {
                    call.Fail(ControlErrors::kInvalidParams, Format("'limit' has to be an integer from 1 to {}", kMaxProfileRows));
                    return;
                }
                limit = *given;
            }

            ScriptProfiler& profiler = ScriptProfiler::GetInstance();
            if (*enable) {
                profiler.SetEnabled(**enable);
            }
            call.Reply([&profiler, limit](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("enabled", ScriptProfiler::IsRecording());
                writer.Key("functions");
                WriteFunctions(writer, profiler, static_cast<size_t>(limit));
                writer.Key("hooks");
                WriteHooks(writer, profiler, static_cast<size_t>(limit));
                writer.EndObject();
            });
            if (reset->value_or(false)) {
                profiler.Reset();
            }
        }

    }  // namespace

    void RegisterScriptControl(ControlService& service, FileSystem& files) {
        service.SetScriptErrorCategory(ScriptLog::kCategory);
        service.RegisterHandler("script_list", [&files](ControlCall& call) { HandleList(call, files); });
        service.RegisterHandler("script_read", [&files](ControlCall& call) { HandleRead(call, files); });
        service.RegisterHandler("script_write", [&files](ControlCall& call) { HandleWrite(call, files); });
        service.RegisterHandler("script_reload", HandleReload);
        service.RegisterHandler("script_guide", [&service](ControlCall& call) { HandleGuide(call, service); });
        service.RegisterHandler("script_profile", HandleProfile);
        // The handler owns the log: it listens as long as the method is registered
        service.RegisterHandler("script_log", [log = New<ScriptLog>()](ControlCall& call) { HandleLog(call, *log); });

        service.DescribeMethod("script_list", {"Lists the script files under assets/ as virtual paths", {}, /*quiet=*/true});
        service.DescribeMethod("script_read", {"Answers the text of a script file", {{"path", "string", true, "The virtual path of the script, assets/...luau"}}, /*quiet=*/true});
        service.DescribeMethod(
            "script_write",
            {"Writes a script file to disk (no undo), reloads it where it runs; answers whether it was created and swapped, why it does not compile and which field values on nodes it no longer uses",
             {{"path", "string", true, "The virtual path of the script, assets/...luau"},
              {"text", "string", true, Format("The whole text of the file, or what replaces 'old'; the file holds at most {} bytes", kMaxScriptBytes)},
              {"old", "string", false, "The one place of the existing file that 'text' replaces; the whole file is written when omitted"}}});
        service.DescribeMethod(
            "script_reload",
            {"Reads the changed script files again and replaces the running code; answers per script whether it was swapped, why it could not be and which field values on nodes it no longer uses",
             {{"path", "string", false, "The virtual path of one script; every script of every scene when omitted"}}});
        service.DescribeMethod("script_guide", {"The script API of this app: the roots, events and components; with a type its fields and methods, and those of its ancestors",
                                                {{"type", "string", false, "A type of the app; the index of the API when omitted or empty"}},
                                                /*quiet=*/true});
        service.DescribeMethod("script_log", {"The lines scripts printed and their errors since a mark",
                                              {{"mark", "integer", false, Format("The 'next' of an earlier answer; the newest {} lines at most when omitted", ControlLog::kMaxLogSinceLines)}},
                                              /*quiet=*/true});
        service.DescribeMethod("script_profile", {"Where the time of scripts goes while profiling is on: the functions by their own time, the hooks and event handlers per script file, hottest first",
                                                  {{"enable", "boolean", false, "Turns profiling on or off; it is off at start"},
                                                   {"reset", "boolean", false, "Drop what was recorded, after answering"},
                                                   {"limit", "integer", false, Format("The rows of each list, 1 to {} (default {})", kMaxProfileRows, kDefaultProfileRows)}},
                                                  /*quiet=*/true});
    }

    void RegisterScriptControl(ControlService& service) {
        RegisterScriptControl(service, CoreManager::GetFileSystem());
        RegisterScriptStateControl(service, [] {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            return scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        });
    }

}  // namespace BECore

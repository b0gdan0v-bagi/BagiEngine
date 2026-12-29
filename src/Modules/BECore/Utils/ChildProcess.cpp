#include "ChildProcess.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcessPipes.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

namespace BECore {

    namespace {

#if defined(SDL_PLATFORM_WINDOWS)
        constexpr char kPathListSeparator = ';';
        constexpr bool kVariableNamesIgnoreCase = true;
        constexpr StringView kHomeVariable = "USERPROFILE";
        constexpr StringView kProgramExtension = ".exe";
#else
        constexpr char kPathListSeparator = ':';
        constexpr bool kVariableNamesIgnoreCase = false;
        constexpr StringView kHomeVariable = "HOME";
        constexpr StringView kProgramExtension = "";
        constexpr Array<StringView, 2> kSystemProgramFolders = {"/opt/homebrew/bin", "/usr/local/bin"};
#endif

        /// Below the home folder: where the installers of the agents' own programs put them
        constexpr Array<StringView, 3> kHomeProgramFolders = {".local/bin", ".claude/local", ".opencode/bin"};

        constexpr StringView kPathVariable = "PATH";
        constexpr uint32_t kReadWaitMs = 20;
        /// Lines nobody has taken yet; past this the program waits on its full pipe
        constexpr size_t kMaxQueuedBytes = 64 * 1024 * 1024;
        /// Reads of what is left after the end; a grandchild that keeps writing into the pipe is not followed for ever
        constexpr uint32_t kMaxLastReads = 64;

        /// The value of the variable @p name when @p entry (`name=value`) is that variable
        Optional<StringView> VariableValue(StringView entry, StringView name) {
            if (entry.size() <= name.size() || entry[name.size()] != '=') {
                return std::nullopt;
            }
            const StringView head = entry.substr(0, name.size());
            if (kVariableNamesIgnoreCase ? !AsciiText::EqualsIgnoreCase(head, name) : head != name) {
                return std::nullopt;
            }
            return entry.substr(name.size() + 1);
        }

        bool StartsWithPrefix(StringView entry, StringView prefix) {
            return kVariableNamesIgnoreCase ? AsciiText::StartsWithIgnoreCase(entry, prefix) : entry.starts_with(prefix);
        }

        bool HasFolder(StringView name) {
#if defined(SDL_PLATFORM_WINDOWS)
            return name.find_first_of("/\\") != StringView::npos;
#else
            return name.find('/') != StringView::npos;
#endif
        }

        Optional<String> RunnableAt(Path path) {
            if (!kProgramExtension.empty() && PathExtension(path.View()).empty()) {
                path = Path(Format("{}{}", path.View(), kProgramExtension));
            }
            const auto info = GetFileInfo(path.View());
            const String text(path.View());
            if (!info || info->kind != FileKind::File || !Detail::IsRunnableFile(text)) {
                return std::nullopt;
            }
            return text;
        }

    }  // namespace

    std::expected<Vector<String>, String> ChildEnvironment(const ChildEnvironmentChanges& changes) {
        SDL_Environment* own = SDL_CreateEnvironment(true);
        char** variables = own != nullptr ? SDL_GetEnvironmentVariables(own) : nullptr;
        if (variables == nullptr) {
            const String error = Format("cannot read the environment: {}", SDL_GetError());
            SDL_DestroyEnvironment(own);
            return std::unexpected(error);
        }
        Vector<String> environment;
        bool appended = changes.pathFolder.empty();
        for (char** entry = variables; *entry != nullptr; ++entry) {
            const StringView text(*entry);
            const auto isNamed = [text](const String& name) { return VariableValue(text, name).has_value(); };
            if (std::any_of(changes.removedNames.begin(), changes.removedNames.end(), isNamed) ||
                std::any_of(changes.removedPrefixes.begin(), changes.removedPrefixes.end(), [text](const String& prefix) { return StartsWithPrefix(text, prefix); }) ||
                std::any_of(changes.added.begin(), changes.added.end(), [&isNamed](const Pair<String, String>& variable) { return isNamed(variable.first); })) {
                continue;
            }
            environment.emplace_back(text);
            if (!appended && VariableValue(text, kPathVariable)) {
                environment.back().push_back(kPathListSeparator);
                environment.back().append(changes.pathFolder.data(), changes.pathFolder.size());
                appended = true;
            }
        }
        SDL_free(variables);
        SDL_DestroyEnvironment(own);
        if (!appended) {
            environment.push_back(Format("{}={}", kPathVariable, changes.pathFolder));
        }
        for (const Pair<String, String>& variable : changes.added) {
            environment.push_back(Format("{}={}", variable.first, variable.second));
        }
        return environment;
    }

    std::expected<UniquePtr<ChildProcess>, String> ChildProcess::Start(ChildProcessOptions options) {
        if (options.arguments.empty() || options.arguments.front().empty()) {
            return std::unexpected(String("no program to run"));
        }
        const String program = options.arguments.front();
        if constexpr (!Thread::kAvailable) {
            return std::unexpected(Format("cannot run {}: this build has no threads", program));
        }
        auto file = ResolveStartProgram(program);
        if (!file) {
            return std::unexpected(std::move(file.error()));
        }
        const auto environment = ChildEnvironment({.removedNames = options.removedVariables, .pathFolder = HasFolder(program) ? PathParent(program) : StringView()});
        if (!environment) {
            return std::unexpected(environment.error());
        }
        options.arguments.front() = std::move(*file);
        auto pipes = Detail::SpawnChild(options.arguments, options.workingDirectory, *environment);
        if (!pipes) {
            return std::unexpected(pipes.error());
        }
        auto child = MakeUnique<ChildProcess>(PassKey<ChildProcess>{}, std::move(options), std::move(*pipes));
        child->_thread = Thread("Child process", [raw = child.get()] { raw->Follow(); });
        return child;
    }

    ChildProcess::ChildProcess(PassKey<ChildProcess>, ChildProcessOptions options, UniquePtr<Detail::IChildPipes> pipes) : _options(std::move(options)), _pipes(std::move(pipes)) {}

    ChildProcess::~ChildProcess() {
        Terminate();
        if (_thread.joinable()) {
            _thread.join();
        }
    }

    Optional<int> ChildProcess::Poll(Vector<String>& lines) {
        lines.clear();
        LockGuard lock(_mutex);
        lines.swap(_lines);
        _queuedBytes = 0;
        return _exitCode;
    }

    String ChildProcess::GetErrorTail() const {
        LockGuard lock(_mutex);
        return _errorTail;
    }

    void ChildProcess::Follow() {
        String output;
        String errors;
        Optional<uint64_t> askedAt;
        bool killed = false;
        Optional<int> exitCode;
        while (!exitCode) {
            if (_terminate && !askedAt) {
                _pipes->Signal(Detail::ChildSignal::Terminate);
                askedAt = SDL_GetTicks();
            }
            if (askedAt && !killed && SDL_GetTicks() - *askedAt >= _options.killGraceMs) {
                _pipes->Signal(Detail::ChildSignal::Kill);
                killed = true;
            }
            // The end is noted before the read, so everything the program wrote before it ended is in the pipes by then
            exitCode = _pipes->Exited();
            if (exitCode) {
                break;
            }
            bool full = false;
            {
                LockGuard lock(_mutex);
                full = _queuedBytes >= kMaxQueuedBytes;
            }
            output.clear();
            errors.clear();
            _pipes->Read(output, errors, !full || askedAt.has_value(), kReadWaitMs);
            Take(output, errors);
        }
        for (uint32_t read = 0; read < kMaxLastReads; ++read) {
            output.clear();
            errors.clear();
            _pipes->Read(output, errors, true, 0);
            if (output.empty() && errors.empty()) {
                break;
            }
            Take(output, errors);
        }
        // What the program started and left behind goes with it when the caller asked for the end
        if (askedAt) {
            _pipes->Signal(Detail::ChildSignal::Kill);
        }
        Finish(*exitCode);
    }

    void ChildProcess::Take(StringView output, StringView errors) {
        if (!errors.empty()) {
            LockGuard lock(_mutex);
            _errorTail.append(errors.data(), errors.size());
            if (_errorTail.size() > _options.errorTailBytes) {
                _errorTail.erase(0, _errorTail.size() - _options.errorTailBytes);
            }
        }
        // Both are cut before the answer: neither may be skipped by the other's news
        const bool errorNews = _options.errorLines && CutLines(errors, _partialError);
        const bool outputNews = CutLines(output, _partialOutput);
        if ((errorNews || outputNews) && _options.onActivity) {
            _options.onActivity();
        }
    }

    bool ChildProcess::CutLines(StringView chunk, Partial& partial) {
        bool news = false;
        while (!chunk.empty()) {
            const size_t end = chunk.find('\n');
            const StringView piece = chunk.substr(0, end);
            if (!partial.dropping) {
                if (partial.text.size() + piece.size() > _options.maxLineBytes) {
                    partial.text.clear();
                    partial.dropping = true;
                } else {
                    partial.text.append(piece.data(), piece.size());
                }
            }
            if (end == StringView::npos) {
                break;
            }
            chunk.remove_prefix(end + 1);
            if (partial.dropping) {
                partial.dropping = false;
                continue;
            }
            if (!partial.text.empty() && partial.text.back() == '\r') {
                partial.text.pop_back();
            }
            LockGuard lock(_mutex);
            _queuedBytes += partial.text.size() + 1;
            _lines.push_back(std::move(partial.text));
            partial.text.clear();
            news = true;
        }
        return news;
    }

    void ChildProcess::Finish(int exitCode) {
        {
            LockGuard lock(_mutex);
            // A last line with no end is a line
            for (Partial* partial : {&_partialError, &_partialOutput}) {
                if (!partial->text.empty()) {
                    _lines.push_back(std::move(partial->text));
                    partial->text.clear();
                }
            }
            _exitCode = exitCode;
        }
        if (_options.onActivity) {
            _options.onActivity();
        }
    }

    Vector<String> ProgramSearchFolders(StringView pathVariable, StringView home) {
        Vector<String> folders;
        while (!pathVariable.empty()) {
            const size_t end = pathVariable.find(kPathListSeparator);
            StringView entry = pathVariable.substr(0, end);
#if defined(SDL_PLATFORM_WINDOWS)
            // The quotes a person puts around a folder with a space are no part of its name
            if (entry.size() >= 2 && entry.front() == '"' && entry.back() == '"') {
                entry = entry.substr(1, entry.size() - 2);
            }
#endif
            if (PathIsAbsolute(entry)) {
                folders.emplace_back(entry);
            }
            if (end == StringView::npos) {
                break;
            }
            pathVariable.remove_prefix(end + 1);
        }
        if (PathIsAbsolute(home)) {
            for (const StringView folder : kHomeProgramFolders) {
                const Path full = Path(home) / folder;
                folders.emplace_back(full.View());
            }
        }
#if !defined(SDL_PLATFORM_WINDOWS)
        for (const StringView folder : kSystemProgramFolders) {
            folders.emplace_back(folder);
        }
#endif
        return folders;
    }

    Optional<String> FindProgramIn(StringView name, const Vector<String>& folders) {
        if (name.empty()) {
            return std::nullopt;
        }
        if (HasFolder(name)) {
            return RunnableAt(Path(name));
        }
        for (const String& folder : folders) {
            if (Optional<String> found = RunnableAt(Path(StringView(folder)) / name)) {
                return found;
            }
        }
        return std::nullopt;
    }

    Optional<String> FindProgram(StringView name) {
        // Not SDL_getenv: on Windows it answers in the ANSI code page, and a home folder may be spelled beyond it
        const auto environment = ChildEnvironment();
        if (!environment) {
            return FindProgramIn(name, ProgramSearchFolders({}, {}));
        }
        const auto value = [&environment](StringView variable) {
            for (const String& entry : *environment) {
                if (const Optional<StringView> found = VariableValue(entry, variable)) {
                    return *found;
                }
            }
            return StringView();
        };
        return FindProgramIn(name, ProgramSearchFolders(value(kPathVariable), value(kHomeVariable)));
    }

    std::expected<String, String> ResolveStartProgram(StringView name) {
#if defined(SDL_PLATFORM_WINDOWS)
        if (!name.empty() && name.find_first_of("/\\:") == StringView::npos) {
            Vector<String> loader = Detail::WindowsSystemFolders();
            // An empty one would name the current folder
            if (const Path own = ExecutableDirectory(); !own.Empty()) {
                loader.insert(loader.begin(), String(own.View()));
            }
            Optional<String> found = FindProgramIn(name, loader);
            if (!found) {
                found = FindProgram(name);
            }
            if (!found) {
                return std::unexpected(Format("could not start {}: no such program beside this one, in Windows or on PATH", name));
            }
            // cmd.exe reads a `/` in its own name as the start of a switch
            std::replace(found->begin(), found->end(), '/', '\\');
            return std::move(*found);
        }
#endif
        return String(name);
    }

}  // namespace BECore

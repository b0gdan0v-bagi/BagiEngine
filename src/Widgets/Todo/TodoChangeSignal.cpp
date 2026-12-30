#include "TodoChangeSignal.h"

#include <BECore/File/File.h>
#include <BECore/File/HomeFolder.h>
#include <Widgets/Todo/TodoText.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kChangedFileVariable = "TODO_CHANGED_FILE";
        constexpr StringView kDefaultFile = ".claude/todo/changed.json";

    }  // namespace

    Path ResolveTodoChangedPath(FunctionRef<StringView(StringView)> variable) {
        const Path home = HomeFolder(variable);
        if (const StringView file = variable(kChangedFileVariable); !file.empty()) {
            return ExpandHome(file, home);
        }
        return home.Empty() ? Path() : home / kDefaultFile;
    }

    Path ResolveTodoChangedFile() {
        const TodoEnvironment environment({kChangedFileVariable});
        return ResolveTodoChangedPath(environment);
    }

    double TodoSteadySeconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void TodoChangeSignal::SetPath(Path path) {
        _path = std::move(path);
        _seen.reset();
        _looked = false;
    }

    bool TodoChangeSignal::Check(double now) {
        if (_path.Empty() || (_looked && now - _lastLook < kTodoSignalCheckSeconds)) {
            return false;
        }
        const bool first = !_looked;
        _looked = true;
        _lastLook = now;
        const Optional<FileInfo> info = GetFileInfo(_path.View());
        const Optional<int64_t> modified = info ? Optional<int64_t>(info->modifyTimeNs) : std::nullopt;
        const bool changed = !first && modified && modified != _seen;
        _seen = modified;
        return changed;
    }

}  // namespace BECore

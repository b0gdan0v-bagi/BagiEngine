#include "TodoChangeSignal.h"

#include <BECore/File/File.h>

namespace BECore {

    namespace {

        constexpr StringView kChangedFileVariable = "TODO_CHANGED_FILE";
        constexpr StringView kHomeVariable = "HOME";
        constexpr StringView kWindowsHomeVariable = "USERPROFILE";
        constexpr StringView kHomePrefix = "~/";
        constexpr StringView kDefaultFile = ".claude/todo/changed.json";

    }  // namespace

    Path ResolveTodoChangedPath(FunctionRef<StringView(StringView)> variable) {
        const StringView home = [&] {
            const StringView posix = variable(kHomeVariable);
            return posix.empty() ? variable(kWindowsHomeVariable) : posix;
        }();
        if (const StringView file = variable(kChangedFileVariable); !file.empty()) {
            if (file.starts_with(kHomePrefix) && !home.empty()) {
                return Path(home) / file.substr(kHomePrefix.size());
            }
            return Path(file);
        }
        return home.empty() ? Path() : Path(home) / kDefaultFile;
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

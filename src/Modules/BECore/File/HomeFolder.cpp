#include "HomeFolder.h"

namespace BECore {

    Path HomeFolder(FunctionRef<StringView(StringView)> variable) {
#ifdef _WIN32
        // The platform's own name first: a `HOME` there is what some Unix-like shell added
        if (const StringView profile = variable("USERPROFILE"); !profile.empty()) {
            return Path(profile);
        }
#endif
        return Path(variable("HOME"));
    }

    Path ExpandHome(StringView text, const Path& home) {
        if (home.Empty() || !text.starts_with('~') || (text.size() > 1 && !PathIsSeparator(text[1]))) {
            return Path(text);
        }
        // Every separator goes: what is left of `~//a` would be absolute and replace the home folder
        StringView rest = text.substr(1);
        while (!rest.empty() && PathIsSeparator(rest.front())) {
            rest.remove_prefix(1);
        }
        return rest.empty() ? home : home / rest;
    }

}  // namespace BECore

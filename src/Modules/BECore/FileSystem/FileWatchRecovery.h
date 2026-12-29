#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Containers.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    // What a watch backend does after it lost events, kept apart from the OS calls so that every platform can test it

    /// One watch of a kernel that watches single folders (inotify): the folder it is on and the directory the facade added, the root
    /// of its tree. Roots that overlap hold the same descriptor for a folder they share
    struct FileWatchDescriptor {
        int wd = -1;
        Path dir;
        Path root;
        bool recursive = false;
    };

    /**
     * Which folders were made, moved or removed during a loss is unknown: drops every entry of the recursive roots of @p watched and
     * has @p addTree watch each of those trees again (it appends to @p watched). The entries of non-recursive roots stay.
     * @return the descriptors that were held before and that no entry holds now, each once, for the caller to remove
     */
    inline Vector<int> RewatchRecursiveRoots(Vector<FileWatchDescriptor>& watched, FunctionRef<void(const Path& root)> addTree) {
        // Collected first: addTree appends
        Vector<Path> roots;
        for (const FileWatchDescriptor& entry : watched) {
            if (entry.recursive && entry.dir == entry.root) {
                roots.push_back(entry.root);
            }
        }

        Vector<int> dropped;
        for (const Path& root : roots) {
            for (size_t i = watched.size(); i-- > 0;) {
                if (watched[i].root == root) {
                    dropped.push_back(watched[i].wd);
                    watched.erase(watched.begin() + static_cast<ptrdiff_t>(i));
                }
            }
        }
        for (const Path& root : roots) {
            addTree(root);
        }

        Vector<int> released;
        for (const int wd : dropped) {
            bool held = false;
            for (const FileWatchDescriptor& entry : watched) {
                held = held || entry.wd == wd;
            }
            for (const int known : released) {
                held = held || known == wd;
            }
            if (!held) {
                released.push_back(wd);
            }
        }
        return released;
    }

    /// The folder to post anew for a lost-events event at @p eventPath, for the watched folder @p root: the root when the event is at or
    /// above it, the folder of the event when that is inside, empty when it is elsewhere
    inline Path FindLostSubtree(const Path& root, const Path& eventPath) {
        // Asked first, so a trailing separator on the event still gives the root as it is
        if (root.IsUnder(eventPath)) {
            return root;
        }
        return eventPath.IsUnder(root) ? eventPath : Path();
    }

}  // namespace BECore

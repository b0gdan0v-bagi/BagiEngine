#pragma once

#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using ExportTree = Vector<Pair<String, String>>;

    /// Every file below @p folder with its bytes, sorted by path
    inline ExportTree ReadExportTree(const Path& folder) {
        ExportTree tree;
        const auto walked = WalkDirectory(folder.View(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
            if (kind == FileKind::File) {
                tree.emplace_back(String(relative.data(), relative.size()), ReadFile(folder / relative));
            }
            return true;
        });
        EXPECT_TRUE(walked.has_value()) << folder.CStr();
        eastl::sort(tree.begin(), tree.end());
        return tree;
    }

    inline Vector<String> ExportTreeNames(const ExportTree& tree) {
        Vector<String> names;
        for (const auto& [name, text] : tree) {
            names.push_back(name);
        }
        return names;
    }

}  // namespace BECore::Tests

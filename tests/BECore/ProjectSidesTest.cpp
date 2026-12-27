#include <Common/Printers.h>
#include <Widgets/Projects/ProjectSides.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        BagiCiBuild BuildAt(int64_t id, StringView madeAt) {
            BagiCiBuild build;
            build.id = id;
            build.madeAt = String(madeAt);
            return build;
        }

        const ProjectBuildRecord kRecord{"Cats", 7, "ab", "mac", "2026-12-01T10:00:00Z", "files", "stamp"};

    }  // namespace

    TEST(ProjectSidesTest, EveryCombinationOfEditsAndBuildsHasItsSide) {
        const BagiCiBuild own = BuildAt(7, "2026-12-01T10:00:00Z");
        const BagiCiBuild newer = BuildAt(8, "2026-12-02T10:00:00Z");

        for (const BagiCiBuild* latest : {static_cast<const BagiCiBuild*>(nullptr), &own}) {
            EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Unchanged, latest), ProjectSide::Same);
            EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Edited, latest), ProjectSide::EditedHere);
        }
        EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Unchanged, &newer), ProjectSide::NewerInBuilds);
        EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Edited, &newer), ProjectSide::BothChanged);
        EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Unknown, &newer), ProjectSide::Unknown);
        EXPECT_EQ(CompareProjectSides(std::nullopt, ProjectEdits::Unchanged, &newer), ProjectSide::Unknown);
    }

    TEST(ProjectSidesTest, AnOlderLatestBuildIsNothingToUpdateTo) {
        const BagiCiBuild older = BuildAt(6, "2026-11-30T10:00:00Z");

        EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Unchanged, &older), ProjectSide::Same);
        EXPECT_EQ(CompareProjectSides(kRecord, ProjectEdits::Edited, &older), ProjectSide::EditedHere);
    }

}  // namespace BECore::Tests

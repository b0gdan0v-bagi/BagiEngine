#include "ProjectHistoryControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <EASTL/algorithm.h>
#include <Generated/ProjectHistoryControl.gen.hpp>
#include <Widgets/Feedback/ControlClientLabel.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kHistoryMethod = "project_history";
        constexpr StringView kRestoreMethod = "project_restore";

        uint64_t AgeSeconds(int64_t timeMs) {
            const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            return static_cast<uint64_t>(eastl::max<int64_t>(now - timeMs, 0) / 1000);
        }

        /// The first kMaxHistoryPaths of @p paths; true when some were left out
        bool Views(const Vector<String>& paths, ArenaVector<TextView>& out) {
            const size_t count = eastl::min(paths.size(), kMaxHistoryPaths);
            out.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                out.push_back(TextView(StringView(paths[i])));
            }
            return count < paths.size();
        }

        /// The member @p key as a whole number from 1; nothing when it is absent, an error when it is something else
        std::expected<Optional<uint64_t>, ControlError> ReadCount(JsonView params, StringView key) {
            const Optional<int64_t> number = GetParamInt(params, key);
            if (number && *number >= 1) {
                return Optional<uint64_t>(static_cast<uint64_t>(*number));
            }
            if (!number && !FindParam(params, key)) {
                return Optional<uint64_t>();
            }
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'{}' has to be a whole number from 1"_format(key)));
        }

        void ReplyPoint(ControlCall& call, const ProjectHistory& history, uint64_t number) {
            const auto point = history.Point(number);
            if (!point) {
                call.Fail(ProjectHistoryErrors::kUnknownPoint, point.error());
                return;
            }
            ProjectPointAnswer answer;
            answer.point = point->number;
            answer.timeMs = point->timeMs;
            answer.ageSeconds = AgeSeconds(point->timeMs);
            if (!point->author.empty()) {
                answer.author = TextView(StringView(point->author));
            }
            answer.label = TextView(StringView(point->label));
            const bool cutAdded = Views(point->added, answer.added);
            const bool cutChanged = Views(point->changed, answer.changed);
            const bool cutRemoved = Views(point->removed, answer.removed);
            bool cut = cutAdded || cutChanged || cutRemoved;
            if (!point->notKept.empty()) {
                cut = Views(point->notKept, answer.notKept.emplace()) || cut;
            }
            if (cut) {
                answer.truncated = true;
            }
            call.ReplyObject(answer);
        }

        void ReplyList(ControlCall& call, const ProjectHistory& history, uint64_t limit) {
            const auto points = history.Points();
            if (!points) {
                call.Fail(ProjectHistoryErrors::kNoHistory, points.error());
                return;
            }
            const size_t count = eastl::min(points->size(), static_cast<size_t>(limit));
            ProjectHistoryAnswer answer;
            answer.total = points->size();
            if (count < points->size()) {
                answer.truncated = true;
            }
            answer.points.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                const ProjectPoint& point = (*points)[i];
                ProjectPointRowAnswer& row = answer.points.emplace_back();
                row.point = point.number;
                row.timeMs = point.timeMs;
                row.ageSeconds = AgeSeconds(point.timeMs);
                if (!point.author.empty()) {
                    row.author = TextView(StringView(point.author));
                }
                row.label = TextView(StringView(point.label));
                row.added = point.added.size();
                row.changed = point.changed.size();
                row.removed = point.removed.size();
            }
            call.ReplyObject(answer);
        }

        void HandleHistory(ControlCall& call, const ProjectHistorySession& session) {
            const ProjectHistory* const history = session.FindHistory();
            if (history == nullptr) {
                call.Fail(ProjectHistoryErrors::kNoHistory, session.GetOffReason());
                return;
            }
            const auto point = ReadCount(call.Params(), "point");
            const auto limit = ReadCount(call.Params(), "limit");
            if (!point || !limit) {
                call.Fail(!point ? point.error() : limit.error());
                return;
            }
            if (*point) {
                ReplyPoint(call, *history, **point);
                return;
            }
            ReplyList(call, *history, eastl::min<uint64_t>(limit->value_or(kDefaultHistoryPoints), kMaxHistoryPoints));
        }

        /// The `paths` of a restore; empty when absent, which restores all
        std::expected<Vector<String>, ControlError> ReadPaths(JsonView params) {
            const auto refuse = [] { return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'paths' has to be a non-empty list of project paths")); };
            Vector<String> paths;
            const Optional<JsonView> list = FindParam(params, "paths");
            if (!list || list->IsNull()) {
                return paths;
            }
            if (!list->IsArray()) {
                return refuse();
            }
            for (const JsonView item : list->Items()) {
                String path;
                if (!item.ReadText(path) || path.empty()) {
                    return refuse();
                }
                paths.push_back(std::move(path));
            }
            // An empty list would read as "all", which the caller did not say
            if (paths.empty()) {
                return refuse();
            }
            return paths;
        }

        void HandleRestore(ControlCall& call, ControlService& service, ProjectHistorySession& session) {
            const auto point = ReadCount(call.Params(), "point");
            if (!point || !*point) {
                call.Fail(ControlErrors::kInvalidParams, "'point' has to be the number of a restore point (project_history lists them)");
                return;
            }
            const auto paths = ReadPaths(call.Params());
            if (!paths) {
                call.Fail(paths.error());
                return;
            }
            Array<char, kControlClientLabelSize> buffer{};
            const StringView author = call.GetClient() != nullptr ? ControlClientLabel(call.GetClient(), buffer) : StringView();
            const auto restored = session.Restore(**point, *paths, author);
            if (!restored) {
                call.Fail(restored.error());
                return;
            }
            // The person sees the files an agent's restore changed
            for (const String& path : restored->written) {
                service.ReportFileTouch(path);
            }
            for (const String& path : restored->removed) {
                service.ReportFileTouch(path, ControlFileChange::PastUndo);
            }
            ProjectRestoreAnswer answer;
            answer.point = **point;
            answer.before = restored->before;
            const bool cutWritten = Views(restored->written, answer.written);
            const bool cutRemoved = Views(restored->removed, answer.removed);
            const bool cutLeft = Views(restored->left, answer.left);
            if (cutWritten || cutRemoved || cutLeft) {
                answer.truncated = true;
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterProjectHistoryControl(ControlService& service, ProjectHistorySession& session) {
        service.RegisterHandler(kHistoryMethod, [&session](ControlCall& call) { HandleHistory(call, session); });
        service.RegisterHandler(kRestoreMethod, [&service, &session](ControlCall& call) { HandleRestore(call, service, session); });
        service.DescribeMethod(kHistoryMethod, {"The restore points of the open project's files, newest first, or with point what one of them changed",
                                                {{"point", "integer", false, "A point to show the files of"}, {"limit", "integer", false, "Most points to list"}},
                                                /*quiet=*/true});
        service.DescribeMethod(kRestoreMethod, {"Brings the project's files, or some of them, back to a restore point and has the editor take them in; the files as they were stay a point",
                                                {{"point", "integer", true, "A point of project_history"}, {"paths", "array", false, "Files to restore, all when left out"}}});
    }

    void UnregisterProjectHistoryControl(ControlService& service) {
        service.UnregisterHandler(kHistoryMethod);
        service.UnregisterHandler(kRestoreMethod);
    }

}  // namespace BECore

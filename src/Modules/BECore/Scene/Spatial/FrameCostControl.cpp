#include "FrameCostControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/FrameCosts.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/UI/UIControl.h>
#include <EASTL/sort.h>
#include <Generated/FrameCostControl.gen.hpp>

namespace BECore {

    namespace {

        constexpr int64_t kDefaultLimit = 10;
        constexpr int64_t kMaxLimit = 100;

        struct Names {
            static constexpr auto model = "model"_intern;
            static constexpr auto scatter = "scatter"_intern;
            static constexpr auto mesh = "mesh"_intern;
            static constexpr auto terrain = "terrain"_intern;
            static constexpr auto particles = "particles"_intern;
        };

        CORE_ENUM(FrameCostSort, uint8_t, Triangles, DrawCalls)

        constexpr StringView kSortByTriangles = "triangles";
        constexpr StringView kSortByDrawCalls = "drawCalls";

        /// What the params ask for
        struct FrameCostQuery {
            size_t limit = kDefaultLimit;
            FrameCostSort sort = FrameCostSort::Triangles;
        };

        /// What the answer waits a frame with
        struct FrameCostWait {
            FrameCostQuery query;
            IntrusivePtr<FrameCosts> costs;
            SceneProvider* activeScene = nullptr;
            const RenderQuality* quality = nullptr;
            const FrameStatsCollector* frames = nullptr;
        };

        std::expected<FrameCostQuery, ControlError> ReadQuery(JsonView params) {
            FrameCostQuery query;
            if (FindParam(params, "limit")) {
                const Optional<int64_t> limit = GetParamInt(params, "limit");
                if (!limit || *limit < 1 || *limit > kMaxLimit) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'limit' has to be an integer from 1 to {}", kMaxLimit)));
                }
                query.limit = static_cast<size_t>(*limit);
            }
            if (FindParam(params, "sort")) {
                const Optional<String> sort = GetParamString(params, "sort");
                if (sort && StringView(*sort) == kSortByDrawCalls) {
                    query.sort = FrameCostSort::DrawCalls;
                } else if (!sort || StringView(*sort) != kSortByTriangles) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'sort' has to be \"{}\" or \"{}\"", kSortByTriangles, kSortByDrawCalls)));
                }
            }
            return query;
        }

        PoolString NameOf(FrameCostKind kind) {
            switch (kind) {
                case FrameCostKind::Model:
                    return Names::model;
                case FrameCostKind::Scatter:
                    return Names::scatter;
                case FrameCostKind::Mesh:
                    return Names::mesh;
                case FrameCostKind::Terrain:
                    return Names::terrain;
                case FrameCostKind::Particles:
                    return Names::particles;
            }
            return {};
        }

        /// What a row weighs in the order of the answer: the lit pass and the shadow map together
        uint64_t WeightOf(const FrameCostRow& row, FrameCostSort sort) {
            return sort == FrameCostSort::Triangles ? row.main.triangles + row.shadow.triangles : uint64_t{row.main.drawCalls} + row.shadow.drawCalls;
        }

        FrameCostNumbersAnswer MakeNumbers(uint64_t triangles, uint32_t drawCalls) {
            FrameCostNumbersAnswer numbers;
            numbers.triangles = triangles;
            numbers.drawCalls = drawCalls;
            return numbers;
        }

        FrameCostSourceAnswer MakeSource(const FrameCostRow& row) {
            FrameCostSourceAnswer source;
            source.kind = NameOf(row.source.kind);
            source.name = row.source.name;
            source.node = row.source.node;
            if (!row.source.model.Empty()) {
                source.model = String(row.source.model.ToStringView());
            }
            source.instances = row.instances;
            if (row.source.levels != 0) {
                source.levels = row.source.levels;
            }
            source.triangles = row.main.triangles;
            source.drawCalls = row.main.drawCalls;
            source.shadowTriangles = row.shadow.triangles;
            source.shadowDrawCalls = row.shadow.drawCalls;
            return source;
        }

        /// Why the frame that was waited for left the report of @p scene empty
        String DescribeNotDrawn(const Scene& scene) {
            const SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
            if (system == nullptr || !system->ShowsDrawable()) {
                return "scene '{}' shows no mesh, model, terrain or particles, so there is nothing 3D to measure"_format(scene.GetName().ToStringView());
            }
            if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
                if (Optional<String> undrawn = MakeUndrawn3DNote(*renderer, scene)) {
                    return std::move(*undrawn);
                }
            }
            if (!system->FindViewCamera()) {
                return "scene '{}' has no enabled and visible Camera3DComponent, so no 3D is drawn: add or enable one"_format(scene.GetName().ToStringView());
            }
            return "the 3D of scene '{}' was not drawn in this frame. In the editor the person has to have the Viewport shown; log_since holds what the renderer refused"_format(
                scene.GetName().ToStringView());
        }

        void Answer(ControlCall& call, const FrameCostWait& wait) {
            const Scene* const scene = (*wait.activeScene)();
            if (scene == nullptr) {
                call.Fail(UIControlErrors::kNoScene, "there is no active scene");
                return;
            }
            FrameCostsAnswer answer;
            answer.scene = scene->GetName();
            answer.quality = QualityLevelName(wait.quality->GetShownLevel());
            const FrameCosts& costs = *wait.costs;
            if (!costs.IsDone()) {
                answer.note = DescribeNotDrawn(*scene);
                call.ReplyObject(answer);
                return;
            }
            answer.drawn = true;
            // The statistics of a frame are closed before the calls that waited for its end are answered
            if (const FrameStats* const frame = wait.frames->GetLast()) {
                answer.frame = MakeNumbers(frame->draws.triangles, frame->draws.drawCalls);
            }
            const FrameCostDraws& main = costs.Total(FrameCostPass::Main);
            const FrameCostDraws& shadow = costs.Total(FrameCostPass::Shadow);
            answer.passes.main = MakeNumbers(main.triangles, main.drawCalls);
            answer.passes.shadow = MakeNumbers(shadow.triangles, shadow.drawCalls);

            Vector<const FrameCostRow*> rows;
            rows.reserve(costs.Rows().size());
            for (const FrameCostRow& row : costs.Rows()) {
                rows.push_back(&row);
            }
            const FrameCostSort sort = wait.query.sort;
            // Equal weights keep the order of the report: the pointers lie in one array
            eastl::sort(rows.begin(), rows.end(), [sort](const FrameCostRow* left, const FrameCostRow* right) {
                const uint64_t leftWeight = WeightOf(*left, sort);
                const uint64_t rightWeight = WeightOf(*right, sort);
                return leftWeight != rightWeight ? leftWeight > rightWeight : left < right;
            });
            answer.total = static_cast<uint32_t>(rows.size());
            if (rows.size() > wait.query.limit) {
                answer.truncated = true;
                rows.resize(wait.query.limit);
            }
            answer.sources.reserve(rows.size());
            for (const FrameCostRow* row : rows) {
                answer.sources.push_back(MakeSource(*row));
            }
            call.ReplyObject(answer);
        }

        void HandleFrameCosts(ControlCall& call, SceneProvider& activeScene, const RenderQuality& quality, const FrameStatsCollector& frames) {
            const std::expected<FrameCostQuery, ControlError> query = ReadQuery(call.Params());
            if (!query) {
                call.Fail(query.error());
                return;
            }
            Scene* const scene = activeScene();
            if (scene == nullptr) {
                call.Fail(UIControlErrors::kNoScene, "there is no active scene");
                return;
            }
            FrameCostWait wait{*query, New<FrameCosts>(), &activeScene, &quality, &frames};
            if (SceneSpatialSystem* const system = scene->FindSystem<SceneSpatialSystem>()) {
                system->RequestFrameCosts(wait.costs);
            }
            // A frame of no time: nothing moves on a manual clock
            call.DeferFrames(1, 0.0, [wait = std::move(wait)](ControlCall& done) { Answer(done, wait); });
        }

    }  // namespace

    void RegisterFrameCostControl(ControlService& service, SceneProvider activeScene, const RenderQuality& quality, const FrameStatsCollector& frames) {
        service.RegisterHandler("frame_costs", [scene = std::move(activeScene), &quality, &frames](ControlCall& call) mutable { HandleFrameCosts(call, scene, quality, frames); });
        service.DescribeMethod("frame_costs", {"What is heavy in one drawn frame of the 3D of the active scene, by source; waits that frame",
                                               {{"limit", "integer", false, Format("Sources to answer, 1 to {} (default {})", kMaxLimit, kDefaultLimit)},
                                                {"sort", "string", false, "\"triangles\" (default) or \"drawCalls\", the lit pass and the shadow map together"}},
                                               /*quiet=*/true});
    }

}  // namespace BECore

#include "ShaderReloader.h"

#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    ShaderReloader::ShaderReloader(ShaderLibrary& library, ShaderReplacementRefusal refusal) : _library(library), _refusal(std::move(refusal)) {}

    ShaderReloader::~ShaderReloader() {
        Stop();
    }

    void ShaderReloader::StartWatching(FileWatcher& watcher) {
        const String folder = Format("{}/{}", PoolString(MountPoints::config).ToStringView(), ShaderContent::kFolder);
        const auto takeIn = [this](FileChange& change) {
            _changed.push_back(change.virtualPath);
            // A change applied on request comes outside FileWatcher::Update, and the loop may sleep before the next Update() here
            CoreManager::GetFrameDemand().Request();
        };
        _watch = watcher.WatchFolder(folder, takeIn, "ShaderReloader");
    }

    bool ShaderReloader::Update() {
        if (!_changed.empty()) {
            // Before a finished batch is applied: what changed again is not taken from it
            for (const ShaderId id : _library.FindShadersToReload(Span<const PoolString>(_changed.data(), _changed.size()))) {
                if (std::ranges::find(_queued, id) == _queued.end()) {
                    _queued.push_back(id);
                }
            }
            _changed.clear();
        }
        bool applied = false;
        if (_batch && _batch->IsDone()) {
            applied = ApplyBatch();
        }
        if (!_batch && !_queued.empty()) {
            applied = StartBatch() || applied;
        }
        return applied;
    }

    void ShaderReloader::Stop() {
        _watch.Reset();
        _changed.clear();
        _queued.clear();
        if (_batch) {
            _batch->Wait();
            _batch.Reset();
        }
    }

    Task<Vector<ShaderReloader::Built>> ShaderReloader::Compile(Vector<ShaderReloadJob> jobs) {
        Vector<Built> built;
        built.reserve(jobs.size());
        for (const ShaderReloadJob& job : jobs) {
            bool toolDidNotRun = false;
            auto result = job.Run(&toolDidNotRun);
            built.push_back(Built{job.GetId(), std::move(result), toolDidNotRun});
        }
        jobs.clear();  // the work folders are removed here, not where the handle of the task is dropped
        co_return built;
    }

    bool ShaderReloader::ApplyBatch() {
        auto built = _batch->GetResult();
        _batch.Reset();
        if (!built) {
            return false;
        }
        bool applied = false;
        for (Built& shader : *built) {
            if (std::ranges::find(_queued, shader.id) == _queued.end()) {
                Apply(std::move(shader));
                applied = true;
            }
        }
        return applied;
    }

    void ShaderReloader::Apply(Built built) {
        if (!built.result) {
            _library.ReportProblem(built.id, std::move(built.result.error()), built.toolDidNotRun);
            return;
        }
        const CompiledShader* const previous = _library.Find(built.id);
        if (previous != nullptr && _refusal) {
            if (const Optional<String> why = _refusal(built.id, *previous, *built.result)) {
                _library.ReportProblem(built.id, {Format("the last good shader stays: {}", *why)});
                return;
            }
        }
        _library.Replace(std::move(*built.result));
    }

    bool ShaderReloader::StartBatch() {
        Vector<ShaderReloadJob> jobs;
        bool reported = false;
        for (const ShaderId id : _queued) {
            auto job = _library.PrepareReload(id);
            if (job) {
                jobs.push_back(std::move(*job));
            } else {
                _library.ReportProblem(id, std::move(job.error()));
                reported = true;
            }
        }
        _queued.clear();
        if (!jobs.empty()) {
            _batch = CoreManager::GetTaskManager().Run(Compile(std::move(jobs)), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Compile shaders"));
        }
        return reported;
    }

}  // namespace BECore

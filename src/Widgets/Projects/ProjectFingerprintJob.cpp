#include "ProjectFingerprintJob.h"

namespace BECore {

    void ProjectFingerprintJob::Start(Vector<FingerprintTarget> targets) {
        Cancel();
        _targets = std::move(targets);
        _cancel.store(false, std::memory_order_relaxed);
        _done.store(false, std::memory_order_relaxed);
        _running = true;
        if (_where == FingerprintThread::Background && Thread::kAvailable) {
            _thread = Thread("ProjectFiles", [this] { Run(); });
        } else {
            Run();
        }
    }

    Optional<Vector<ProjectFingerprint>> ProjectFingerprintJob::Poll() {
        if (!_running || !_done.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        Join();
        _running = false;
        return std::move(_results);
    }

    void ProjectFingerprintJob::Cancel() {
        _cancel.store(true, std::memory_order_relaxed);
        Join();
        _running = false;
        _results.clear();
    }

    void ProjectFingerprintJob::Run() {
        _results.clear();
        for (const FingerprintTarget& target : _targets) {
            if (_cancel.load(std::memory_order_relaxed)) {
                break;
            }
            ProjectFingerprint& result = _results.emplace_back();
            result.folder = target.folder;
            if (!target.stamp.empty()) {
                if (const auto stamp = StampProjectFiles(target.folder, &_cancel); stamp && *stamp == target.stamp) {
                    result.unchanged = true;
                    result.files.stamp = target.stamp;
                    continue;
                }
            }
            if (auto files = HashProjectFiles(target.folder, &_cancel)) {
                result.files = std::move(*files);
            } else {
                result.error = std::move(files.error());
            }
        }
        _done.store(true, std::memory_order_release);
    }

    void ProjectFingerprintJob::Join() {
        if (_thread.joinable()) {
            _thread.join();
        }
    }

}  // namespace BECore

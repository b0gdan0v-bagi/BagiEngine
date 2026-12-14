#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    bool MainThreadAwaiter::await_ready() const noexcept {
        return TaskManager::GetInstance().IsMainThread();
    }

    void MainThreadAwaiter::await_suspend(std::coroutine_handle<> handle) noexcept {
        TaskManager::GetInstance().GetScheduler()->Schedule([handle, label = label]() mutable { RunLabeled(label, [&handle] { handle.resume(); }); }, TaskPriority::Normal, ThreadType::MainThread);
    }

    void BackgroundAwaiter::await_suspend(std::coroutine_handle<> handle) noexcept {
        TaskManager::GetInstance().GetScheduler()->Schedule([handle, label = label]() mutable { RunLabeled(label, [&handle] { handle.resume(); }); }, priority, ThreadType::Background);
    }

    void DelayAwaiter::await_suspend(std::coroutine_handle<> handle) noexcept {
        TaskManager::GetInstance().GetScheduler()->ScheduleDelayed([handle]() mutable { handle.resume(); }, delay, TaskPriority::Normal, threadType, clock);
    }

    namespace {

        /// Goes through TaskScheduler::ScheduleYielded (the cooperative queue for a background job of a single-thread
        /// build, otherwise the queue of its own thread type).
        void ScheduleYield(std::coroutine_handle<> handle) noexcept {
            auto& taskManager = TaskManager::GetInstance();
            // The thread type follows the caller: the main thread is the only one in a single-thread build
            const ThreadType threadType = taskManager.IsMainThread() ? ThreadType::MainThread : ThreadType::Background;

            taskManager.GetScheduler()->ScheduleYielded([handle]() mutable { handle.resume(); }, threadType);
        }

    }  // namespace

    void YieldAwaiter::await_suspend(std::coroutine_handle<> handle) noexcept {
        ScheduleYield(handle);
    }

    bool YieldIfNeededAwaiter::await_ready() const noexcept {
        return !TaskManager::GetInstance().ShouldYield();
    }

    void YieldIfNeededAwaiter::await_suspend(std::coroutine_handle<> handle) noexcept {
        ScheduleYield(handle);
    }

}  // namespace BECore

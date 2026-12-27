#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderReloadJob.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <TaskSystem/Task.h>
#include <TaskSystem/TaskHandle.h>
#include <expected>

namespace BECore {

    class ShaderLibrary;

    /// Why the build @p next must not take the place of @p previous, the shader @p id in use, or nullopt
    using ShaderReplacementRefusal = MoveOnlyFunction<Optional<String>(ShaderId id, const CompiledShader& previous, const CompiledShader& next)>;

    /**
     * @brief Builds the shaders whose files changed, on a background task, and puts the results into the library on the main thread
     * (`Shader/CLAUDE.md`, "Reload")
     *
     * One batch runs at a time. A shader changed again while its batch ran is not taken from it and is built in the next one. Main thread only.
     */
    class ShaderReloader {
    public:
        /// @p library outlives the reloader; @p refusal, which may be empty, is asked before a build replaces a shader
        ShaderReloader(ShaderLibrary& library, ShaderReplacementRefusal refusal);

        /// `Stop()`
        ~ShaderReloader();

        ShaderReloader(const ShaderReloader&) = delete;
        ShaderReloader& operator=(const ShaderReloader&) = delete;

        /// Watches `config/shaders` of every layer; a watcher that does not run makes this do nothing
        void StartWatching(FileWatcher& watcher);

        /**
         * @brief Applies the batch that is done and starts the next; call it after `FileWatcher::Update()`
         * @return true when a shader was replaced or a problem reported, so what is shown may have changed
         */
        bool Update();

        /// Ends the watch and waits for the running batch, whose results are dropped. Before the task system shuts down
        void Stop();

        /// Whether a change waits or a batch runs
        [[nodiscard]] bool IsBusy() const {
            return !_changed.empty() || !_queued.empty() || _batch;
        }

    private:
        struct Built {
            ShaderId id;
            std::expected<CompiledShader, Vector<String>> result;
            bool toolDidNotRun = false;
        };

        [[nodiscard]] static Task<Vector<Built>> Compile(Vector<ShaderReloadJob> jobs);
        bool ApplyBatch();
        void Apply(Built built);
        /// True when a shader of the queue could not even be prepared, which is a problem of it
        bool StartBatch();

        ShaderLibrary& _library;
        ShaderReplacementRefusal _refusal;
        FileWatchHandle _watch;
        Vector<PoolString> _changed;  ///< virtual paths the watcher delivered
        Vector<ShaderId> _queued;     ///< shaders to build in the next batch
        IntrusivePtr<TaskHandle<Vector<Built>>> _batch;
    };

}  // namespace BECore

#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/ArtifactPut.h>
#include <Widgets/Artifacts/BagiCi.h>
#include <Widgets/Artifacts/BagiCiRunner.h>
#include <Widgets/Projects/ProjectFingerprintJob.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <expected>

namespace BECore {

    /**
     * @brief Sends one project folder to the artifacts: reads what its files are, has the program `put` it and records the build in the folder
     *
     * The record holds the files as they were before the program packed them, so what changed during the send shows as edited.
     */
    class ProjectSend {
    public:
        ProjectSend(UniquePtr<IBagiCiRunner> runner, ProjectLibrary library, FingerprintThread thread = FingerprintThread::Background)
            : _put(std::move(runner)), _library(std::move(library)), _reading(thread) {}

        /// Starts the send of @p folder with the person's @p note. The error says why nothing started: no @p program, no project, a send
        /// that still runs
        [[nodiscard]] std::expected<void, String> Start(const Optional<String>& program, const Path& folder, StringView note);

        /// The end of the send, answered once: the build, or why nothing was recorded
        [[nodiscard]] Optional<std::expected<BagiCiSent, String>> Poll();

        /// Packing while the files are read here or packed by the program
        [[nodiscard]] BagiCiProgress GetProgress() const {
            return _reading.IsRunning() ? BagiCiProgress() : _put.GetProgress();
        }

        /// Poll then answers that it was cancelled, unless the program had sent the project already
        void Cancel();

        [[nodiscard]] bool IsRunning() const {
            return _running;
        }

    private:
        /// The end of the reading of the files: starts the program
        [[nodiscard]] Optional<std::expected<BagiCiSent, String>> PollReading();
        void Record(const BagiCiBuild& build);

        ArtifactPut _put;
        ProjectLibrary _library;
        ProjectFingerprintJob _reading;
        ProjectFiles _files;
        String _program;
        String _note;
        Path _folder;
        bool _running = false;
        bool _cancelled = false;
    };

}  // namespace BECore

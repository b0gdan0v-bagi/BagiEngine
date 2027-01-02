#pragma once

#include <BECore/File/TextFileWriter.h>
#include <BECore/Logger/ILogSink.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/LogRingBuffer.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The line buffer of a FileSink: a whole log message and the head `[level] [date time.ms] ` of its line fit, so the line is never cut.
    inline constexpr size_t kFileSinkBufferSize = LogEntry::kMaxMessageSize + 64;

    class FileSystem;

    /// Writes the log into a file. While a project is open the file is a plain `*.log` name that is no link, since the settings may be the
    /// project's (Logger/CLAUDE.md, "A project open")
    class FileSink : public ILogSink {
        BE_CLASS(FileSink)

    public:
        FileSink() = default;
        /// The writer's destructor writes the buffered lines and closes the file. The program destroys no sink: there the tail of a run reaches
        /// the file only through FlushLogsEvent
        ~FileSink() override = default;

        void Initialize() override;

        bool IsOpen() const {
            return _writer.IsOpen();
        }

        void Write(LogLevel level, StringView message) override;

        /// For tests: the file system whose open project confines the sinks initialized from now on; nullptr is CoreManager's again
        static void SetFileSystem(const FileSystem* files);

    private:
        void OnLogEvent(const LogEvent& event);

        void OnFlushEvent();

        BE_REFLECT_FIELD String _filename = "engine.log";
        BE_REFLECT_FIELD bool _append = false;
        TextFileWriter<kFileSinkBufferSize> _writer;
        Mutex _mutex{BE_LOCK_SITE("Log file sink")};
        bool _initialized = false;
    };

}  // namespace BECore

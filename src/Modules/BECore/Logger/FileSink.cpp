#include "FileSink.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogTime.h>
#include <BECore/Utils/AsciiText.h>
#include <Generated/FileSink.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kLogExtension = ".log";
        /// What makes a name more than the name of a file in the working folder (a folder, a drive, a stream), and the NUL the OS would cut it at
        constexpr StringView kPathCharacters{"/\\:\0", 4};

        const FileSystem*& FileSystemOfTest() {
            static const FileSystem* files = nullptr;
            return files;
        }

        bool IsProjectOpen() {
            const FileSystem* files = FileSystemOfTest();
            if (files == nullptr && CoreManager::IsInstanceCreated()) {
                files = &CoreManager::GetFileSystem();
            }
            return files != nullptr && !files->GetProjectFolder().Empty();
        }

        /// The file a sink writes for @p name while a project is open, or why it writes none
        std::expected<String, StringView> ConfineLogName(StringView name) {
            if (name.empty() || name == "." || name == ".." || name.find_first_of(kPathCharacters) != StringView::npos) {
                return std::unexpected(StringView("it is not a plain file name"));
            }
            if (PathIsDeviceName(name)) {
                return std::unexpected(StringView("it names a device"));
            }
            String file = AsciiText::EndsWithIgnoreCase(name, kLogExtension) ? String(name) : Format("{}{}", name, kLogExtension);
            if (IsSymbolicLink(file)) {
                return std::unexpected(StringView("it is a link"));
            }
            return file;
        }

    }  // namespace

    void FileSink::SetFileSystem(const FileSystem* files) {
        FileSystemOfTest() = files;
    }

    void FileSink::Initialize() {
        UnsubscribeAll();
        Subscribe<LogEvent, &FileSink::OnLogEvent>(this);
        Subscribe<FlushLogsEvent, &FileSink::OnFlushEvent>(this);

        if (_initialized) {
            return;
        }

        _initialized = true;

        // Here and not in an owner of the sink: the file is opened inside deserialization, by the cook too
        String file = _filename;
        if (IsProjectOpen()) {
            auto confined = ConfineLogName(_filename);
            if (!confined) {
                LOG_WARNING("FileSink: with a project open '{}' is not opened: {}", _filename, confined.error());
                return;
            }
            if (*confined != _filename) {
                LOG_WARNING("FileSink: with a project open '{}' is written as '{}': only a .log file is written", _filename, *confined);
            }
            file = std::move(*confined);
        }

        if (const auto opened = _writer.Open(file, _append ? FileMode::Append : FileMode::Write); !opened) {
            LOG_WARNING("FileSink: cannot open the log file: {}", opened.error());
        }
    }

    void FileSink::OnLogEvent(const LogEvent& event) {
        Write(event.level, event.message);
    }

    void FileSink::OnFlushEvent() {
        LockGuard lock(_mutex);
        _writer.Flush();
    }

    void FileSink::Write(LogLevel level, StringView message) {
        if (!ShouldLog(level) || !_writer.IsOpen()) {
            return;
        }

        const LocalLogTime now = GetLocalLogTime();

        LockGuard lock(_mutex);

        _writer.AppendFormat("[{}] [{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03d}] {}\n", level, now.tm.tm_year + 1900, now.tm.tm_mon + 1, now.tm.tm_mday, now.tm.tm_hour, now.tm.tm_min, now.tm.tm_sec,
                             now.millisecond, message);
    }

}  // namespace BECore

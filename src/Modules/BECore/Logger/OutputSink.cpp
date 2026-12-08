#include "OutputSink.h"

#include <BECore/Logger/LogHistory.h>
#include <Generated/OutputSink.gen.hpp>
#include <cstdio>

#ifdef PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(PLATFORM_ANDROID)
#include <android/log.h>
#endif

namespace BECore {

#if defined(PLATFORM_ANDROID)
    namespace {
        constexpr const char* kAndroidLogTag = "Bagi";

        int AndroidPriority(LogLevel level) {
            switch (level) {
                case LogLevel::Debug:
                    return ANDROID_LOG_DEBUG;
                case LogLevel::Info:
                    return ANDROID_LOG_INFO;
                case LogLevel::Warning:
                    return ANDROID_LOG_WARN;
                case LogLevel::Error:
                    return ANDROID_LOG_ERROR;
                case LogLevel::Fatal:
                    return ANDROID_LOG_FATAL;
            }
            return ANDROID_LOG_FATAL;
        }
    }  // namespace
#endif

    StringView FormatOutputLine(char (&buffer)[kOutputLineSize], LogLevel level, StringView time, StringView message) {
        // The last byte is kept for the terminator
        const FormatResult written = FormatToN(buffer, kOutputLineSize - 1, "[{}] [{}] {}\n", level, time, message);
        const size_t length = std::min(written.size, kOutputLineSize - 1);
        buffer[length] = '\0';
        return StringView{buffer, length};
    }

    void OutputSink::Initialize() {
        UnsubscribeAll();
        Subscribe<LogEvent, &OutputSink::OnLogEvent>(this);
    }

    void OutputSink::OnLogEvent(const LogEvent& event) {
        Write(event.level, event.message);
    }

    void OutputSink::Write(LogLevel level, StringView message) {
#if !defined(PLATFORM_WINDOWS) && !defined(PLATFORM_MACOS) && !defined(PLATFORM_ANDROID)
        // Nowhere to write to, so no line is built either
        return;
#endif
        if (!ShouldLog(level)) {
            return;
        }

        char timeBuffer[kLogTimeLength];
        char lineBuffer[kOutputLineSize];
        const StringView line = FormatOutputLine(lineBuffer, level, FormatLogTimeNow(timeBuffer), message);

#if defined(PLATFORM_WINDOWS)
        OutputDebugStringA(line.data());
        // Where a tool that starts the game reads its log; a window program started by hand has no stderr and this does nothing
        std::fwrite(line.data(), 1, line.size(), stderr);
        std::fflush(stderr);
#elif defined(PLATFORM_MACOS)
        std::fwrite(line.data(), 1, line.size(), stderr);
        std::fflush(stderr);
#elif defined(PLATFORM_ANDROID)
        // An app's stdout and stderr go nowhere on Android: logcat is where `adb logcat -s Bagi` reads it, at its own priority per level
        __android_log_write(AndroidPriority(level), kAndroidLogTag, line.data());
#endif
    }

}  // namespace BECore

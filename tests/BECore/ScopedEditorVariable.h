#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <cstdlib>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// BAGI_EDITOR_DIR unset for a case that wants it so; the value the run was started with comes back with the object
    class ScopedEditorVariable {
    public:
        ScopedEditorVariable() {
            if (const char* value = std::getenv(kEditorDirectoryEnvironmentVariable); value != nullptr) {
                _previous = String(value);
            }
            Set(nullptr);
        }

        ~ScopedEditorVariable() {
            Set(_previous ? _previous->c_str() : nullptr);
        }

        ScopedEditorVariable(const ScopedEditorVariable&) = delete;
        ScopedEditorVariable& operator=(const ScopedEditorVariable&) = delete;

        /// Null unsets
        static void Set(const char* value) {
#if defined(_WIN32)
            EXPECT_EQ(_putenv_s(kEditorDirectoryEnvironmentVariable, value != nullptr ? value : ""), 0);
#else
            EXPECT_EQ(value != nullptr ? setenv(kEditorDirectoryEnvironmentVariable, value, 1) : unsetenv(kEditorDirectoryEnvironmentVariable), 0);
#endif
        }

    private:
        Optional<String> _previous;
    };

}  // namespace BECore::Tests

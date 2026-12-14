#include "EditorLayoutKind.h"

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace BECore {

    namespace {

#if defined(__ANDROID__) || (defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        constexpr EditorLayoutKind kBuildLayout = EditorLayoutKind::Phone;
#else
        constexpr EditorLayoutKind kBuildLayout = EditorLayoutKind::Desktop;
#endif

        EditorLayoutKind& CurrentDefault() {
            static EditorLayoutKind kind = kBuildLayout;
            return kind;
        }

        EditorLayoutKind& CurrentActive() {
            static EditorLayoutKind kind = kBuildLayout;
            return kind;
        }

    }  // namespace

    EditorLayoutKind DefaultEditorLayout() {
        return CurrentDefault();
    }

    void SetDefaultEditorLayout(EditorLayoutKind kind) {
        CurrentDefault() = kind;
    }

    EditorLayoutKind ResolveEditorLayout(EditorLayoutChoice choice) {
        switch (choice) {
            case EditorLayoutChoice::Desktop:
                return EditorLayoutKind::Desktop;
            case EditorLayoutChoice::Phone:
                return EditorLayoutKind::Phone;
            case EditorLayoutChoice::Chat:
                return EditorLayoutKind::Chat;
            case EditorLayoutChoice::Auto:
                break;
        }
        return DefaultEditorLayout();
    }

    EditorLayoutKind GetActiveEditorLayout() {
        return CurrentActive();
    }

    void SetActiveEditorLayout(EditorLayoutKind kind) {
        CurrentActive() = kind;
    }

}  // namespace BECore

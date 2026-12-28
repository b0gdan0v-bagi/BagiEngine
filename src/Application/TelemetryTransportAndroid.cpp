#include <Application/TelemetryTransport.h>

#ifdef PLATFORM_ANDROID

#include <SDL3/SDL_system.h>
#include <jni.h>

namespace BECore {

    namespace {

        // The strings and the array of one call, and the class
        constexpr jint kLocalReferences = 8;

        /// The HTTP status, 0 without one. A Java exception may be left pending: the caller clears it
        jint CallPost(JNIEnv& env, jobject activity, const String& address, const String& type, const String& key, const String& body) {
            // The class comes from the object: a thread of the engine's cannot find a class of the APK by its name
            const jclass activityClass = env.GetObjectClass(activity);
            const jmethodID post = env.GetStaticMethodID(activityClass, "postTelemetry", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[B)I");
            if (post == nullptr) {
                return 0;
            }
            // Each step only after the one before: no JNI call may follow one that threw
            const jstring javaAddress = env.NewStringUTF(address.c_str());
            const jstring javaType = javaAddress != nullptr ? env.NewStringUTF(type.c_str()) : nullptr;
            const jstring javaKey = javaType != nullptr ? env.NewStringUTF(key.c_str()) : nullptr;
            const jbyteArray javaBody = javaKey != nullptr ? env.NewByteArray(static_cast<jsize>(body.size())) : nullptr;
            if (javaBody == nullptr) {
                return 0;
            }
            env.SetByteArrayRegion(javaBody, 0, static_cast<jsize>(body.size()), reinterpret_cast<const jbyte*>(body.data()));
            return env.CallStaticIntMethod(activityClass, post, javaAddress, javaType, javaKey, javaBody);
        }

    }  // namespace

    TelemetryPostResult PostTelemetryThroughActivity(StringView url, StringView key, const TelemetryPiece& piece, const std::atomic<bool>& cancel) {
        auto* const env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        if (env == nullptr || cancel.load()) {
            return TelemetryPostResult::Retry;
        }
        const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (activity == nullptr) {
            env->ExceptionClear();
            return TelemetryPostResult::Retry;
        }
        jint status = 0;
        if (env->PushLocalFrame(kLocalReferences) == 0) {
            status = CallPost(*env, activity, TelemetryPieceAddress(url, piece), String(TelemetryContentType(piece.kind)), String(key), piece.bytes);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                status = 0;
            }
            env->PopLocalFrame(nullptr);
        } else {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(activity);
        return TelemetryPostResultForHttp(status);
    }

    void CancelTelemetryThroughActivity() {
        auto* const env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        if (env == nullptr) {
            return;
        }
        const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (activity == nullptr) {
            env->ExceptionClear();
            return;
        }
        // The references are deleted by hand: the engine's thread never returns to Java, which would free them
        const jclass activityClass = env->GetObjectClass(activity);
        const jmethodID cancel = env->GetStaticMethodID(activityClass, "cancelTelemetry", "()V");
        if (cancel != nullptr) {
            env->CallStaticVoidMethod(activityClass, cancel);
        }
        env->ExceptionClear();
        env->DeleteLocalRef(activityClass);
        env->DeleteLocalRef(activity);
    }

}  // namespace BECore

#endif  // PLATFORM_ANDROID

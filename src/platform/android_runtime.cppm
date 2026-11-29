module;
#include <jni.h>

export module vectext:platform.android_runtime;

export namespace vectext {
// Set the process JVM before loading Android fonts.
auto initialize_android_text(JavaVM *vm) -> bool;
} // namespace vectext

namespace vectext::android {
struct Environment {
    JNIEnv *env{};
    Environment();
    explicit operator bool() const { return env != nullptr; }
};

class LocalFrame {
    JNIEnv *env_;
    bool active_;

  public:
    LocalFrame(JNIEnv *env, int capacity)
        : env_(env), active_(env && env->PushLocalFrame(capacity) == JNI_OK) {}
    ~LocalFrame() {
        if (!env_)
            return;
        if (env_->ExceptionCheck())
            env_->ExceptionClear();
        if (active_)
            env_->PopLocalFrame(nullptr);
    }
    LocalFrame(const LocalFrame &) = delete;
    auto operator=(const LocalFrame &) -> LocalFrame & = delete;
    explicit operator bool() const { return active_; }
};

class GlobalRef {
    jobject reference_{};
    void clear();

  public:
    GlobalRef() = default;
    GlobalRef(JNIEnv *env, jobject reference)
        : reference_(reference ? env->NewGlobalRef(reference) : nullptr) {}
    ~GlobalRef() { clear(); }
    GlobalRef(GlobalRef &&other) : reference_(other.reference_) { other.reference_ = nullptr; }
    auto operator=(GlobalRef &&other) -> GlobalRef & {
        if (this != &other) {
            clear();
            reference_ = other.reference_;
            other.reference_ = nullptr;
        }
        return *this;
    }
    GlobalRef(const GlobalRef &) = delete;
    auto operator=(const GlobalRef &) -> GlobalRef & = delete;
    auto get() const -> jobject { return reference_; }
    explicit operator bool() const { return reference_ != nullptr; }
};
} // namespace vectext::android

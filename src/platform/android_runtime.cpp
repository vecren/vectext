module;
#include <jni.h>

module vectext;
import :platform.android_runtime;

namespace vectext {
namespace {
JavaVM *text_vm{};

struct ThreadAttachment {
    JavaVM *vm{};
    ~ThreadAttachment() {
        if (vm)
            vm->DetachCurrentThread();
    }
};
} // namespace

auto initialize_android_text(JavaVM *vm) -> bool {
    if (!vm)
        return false;
    JavaVM *expected{};
    return __atomic_compare_exchange_n(&text_vm, &expected, vm, false, __ATOMIC_RELEASE,
                                       __ATOMIC_RELAXED) ||
           expected == vm;
}

android::Environment::Environment() {
    auto *vm = __atomic_load_n(&text_vm, __ATOMIC_ACQUIRE);
    if (!vm)
        return;
    const auto status = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (status == JNI_OK)
        return;
    if (status == JNI_EDETACHED && vm->AttachCurrentThreadAsDaemon(&env, nullptr) == JNI_OK) {
        thread_local ThreadAttachment attachment;
        attachment.vm = vm;
    } else {
        env = nullptr;
    }
}

void android::GlobalRef::clear() {
    if (!reference_)
        return;
    Environment current;
    if (current)
        current.env->DeleteGlobalRef(reference_);
    reference_ = nullptr;
}
} // namespace vectext

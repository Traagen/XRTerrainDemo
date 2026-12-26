#include "Permissions.h"
#include "Common.h"

namespace {
// Attaches the native app thread to the Java VM for the lifetime of the object.
class JniScope {
public:
    explicit JniScope(JavaVM* vm) : m_vm(vm) {
        if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return;
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) FATAL("Could not attach to the Java VM");
        m_attached = true;
    }
    ~JniScope() { if (m_attached) m_vm->DetachCurrentThread(); }
    JniScope(const JniScope&) = delete;
    JniScope& operator=(const JniScope&) = delete;
    JNIEnv* env = nullptr;
private:
    JavaVM* m_vm;
    bool m_attached = false;
};
}

bool hasPermission(ANativeActivity* activity, const char* permission) {
    JniScope jni(activity->vm);
    jclass type = jni.env->GetObjectClass(activity->clazz);
    jmethodID check = jni.env->GetMethodID(type, "checkSelfPermission", "(Ljava/lang/String;)I");
    jstring name = jni.env->NewStringUTF(permission);
    const jint result = jni.env->CallIntMethod(activity->clazz, check, name);
    jni.env->DeleteLocalRef(name);
    jni.env->DeleteLocalRef(type);
    return result == 0;  // PackageManager.PERMISSION_GRANTED
}

void requestPermission(ANativeActivity* activity, const char* permission) {
    JniScope jni(activity->vm);
    jclass type = jni.env->GetObjectClass(activity->clazz);
    jmethodID request = jni.env->GetMethodID(type, "requestPermissions", "([Ljava/lang/String;I)V");
    jclass stringType = jni.env->FindClass("java/lang/String");
    jstring name = jni.env->NewStringUTF(permission);
    jobjectArray names = jni.env->NewObjectArray(1, stringType, name);
    jni.env->CallVoidMethod(activity->clazz, request, names, 1);
    if (jni.env->ExceptionCheck()) {
        jni.env->ExceptionDescribe();
        jni.env->ExceptionClear();
    }
    jni.env->DeleteLocalRef(names);
    jni.env->DeleteLocalRef(name);
    jni.env->DeleteLocalRef(stringType);
    jni.env->DeleteLocalRef(type);
}

bool wasPermissionDeclined(ANativeActivity* activity, const char* permission) {
    JniScope jni(activity->vm);
    jclass type = jni.env->GetObjectClass(activity->clazz);
    jmethodID check = jni.env->GetMethodID(type, "shouldShowRequestPermissionRationale", "(Ljava/lang/String;)Z");
    jstring name = jni.env->NewStringUTF(permission);
    const bool declined = jni.env->CallBooleanMethod(activity->clazz, check, name);
    jni.env->DeleteLocalRef(name);
    jni.env->DeleteLocalRef(type);
    return declined;
}

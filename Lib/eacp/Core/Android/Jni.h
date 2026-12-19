#pragma once

#include <jni.h>

#include <string>
#include <string_view>

namespace eacp::Jni
{
void setJavaVM(JavaVM* vm);

// Attaches the calling thread on first use, detaching it when the thread ends.
// Null before setJavaVM.
JNIEnv* currentEnv();

// Any Context will do: its application context is what is kept.
void setContext(JNIEnv* env, jobject anyContext);
jobject applicationContext(JNIEnv* env);

// Set again for each recreated activity; activity() returns a new local
// reference.
void setActivity(JNIEnv* env, jobject activity);
jobject activity(JNIEnv* env);

// Logs and clears a pending exception.
bool failed(JNIEnv* env);

// Clears a pending exception and returns its toString().
std::string takeException(JNIEnv* env);

// Releases every local reference made while it lives.
struct LocalFrame final
{
    explicit LocalFrame(JNIEnv* envToUse, jint capacity = 32);
    ~LocalFrame();

    LocalFrame(const LocalFrame&) = delete;
    LocalFrame& operator=(const LocalFrame&) = delete;

    JNIEnv* env;
    bool pushed;
};

// Usable from any attached thread.
class GlobalRef final
{
public:
    GlobalRef() = default;
    ~GlobalRef();

    GlobalRef(const GlobalRef&) = delete;
    GlobalRef& operator=(const GlobalRef&) = delete;

    void reset(JNIEnv* env, jobject local);
    jobject get() const;

private:
    jobject object = nullptr;
};

std::string toString(JNIEnv* env, jobject text);
jstring toJava(JNIEnv* env, std::u16string_view text);
jstring toJava(JNIEnv* env, std::string_view utf8);

// Null on failure, with the exception left pending.
jbyteArray toJavaBytes(JNIEnv* env, std::string_view bytes);

// Calls a no-argument method; null on any failure, a null target included.
jobject
    callObject(JNIEnv* env, jobject target, const char* name, const char* signature);

// Logs each missing name; classes and constants are global references kept for
// the process.
struct Lookup final
{
    jclass findClass(const char* name);
    jmethodID method(jclass owner, const char* name, const char* signature);
    jmethodID staticMethod(jclass owner, const char* name, const char* signature);
    jfieldID field(jclass owner, const char* name, const char* signature);
    jobject staticObject(jclass owner, const char* name, const char* signature);

    JNIEnv* env;
    bool complete = true;
};

// Filled once per process by T::resolve(Lookup&); null when anything was
// missing.
template <typename T>
const T* resolveOnce(JNIEnv* env)
{
    static const auto* resolved = [env]() -> const T*
    {
        static auto table = T {};
        auto frame = LocalFrame {env};
        auto lookup = Lookup {env};
        table.resolve(lookup);

        return lookup.complete ? &table : nullptr;
    }();

    return resolved;
}
} // namespace eacp::Jni

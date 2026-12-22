from pathlib import Path as P
import sys
rt = P(sys.argv[1])
from stage import stage
stage(rt)
s = (rt/'src/net/ws_posix.cpp').read_text(encoding='utf8')
s = s.replace('#include <SDL_system.h>', """#include <jni.h>
extern JavaVM *gJvm;
extern jclass montickActivityClass;""")
assert s.count("SDL_AndroidGetJNIEnv()") == 1
a = s.index("    auto* env = static_cast<JNIEnv*>")
b = s.index("    if (!ok)", a)
s = s[:a] + """    JNIEnv *env = nullptr;
    bool attached = gJvm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED &&
                    gJvm->AttachCurrentThread(&env, nullptr) == JNI_OK;
    jboolean ok = JNI_FALSE;
    bool handedOff = false;
    if (env && montickActivityClass) {
        auto cls = montickActivityClass;
        auto m = env->GetStaticMethodID(cls, "tlsBridge", "(Ljava/lang/String;III)Z");
        auto h = m ? env->NewStringUTF(host.c_str()) : nullptr;
        if (h) {
            handedOff = true;
            ok = env->CallStaticBooleanMethod(cls, m, h, jint(port), jint(sv[1]), jint(timeout_ms));
            env->DeleteLocalRef(h);
        }
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = JNI_FALSE; }
    }
    if (!handedOff) ::close(sv[1]);
    if (attached) gJvm->DetachCurrentThread();
""" + s[b:]
P("Lab/obj/ws_posix.cpp").write_text(s,encoding="utf8")

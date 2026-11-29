// Host-test stand-in for Android's <jni.h>: only the JavaVM pointer type is
// needed (PLMod_Load forwards it untouched).
#pragma once

extern "C" {
struct JavaVM {
    int reserved;
};
}

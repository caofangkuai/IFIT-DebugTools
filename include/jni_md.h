/* Minimal Windows jni_md.h so the JDK's platform-neutral jni.h/jvmti.h can be
 * used with mingw-w64 (the Linux JDK install only ships include/linux). */
#ifndef _JAVASOFT_JNI_MD_H_
#define _JAVASOFT_JNI_MD_H_

#define JNIEXPORT __declspec(dllexport)
#define JNIIMPORT __declspec(dllimport)
#define JNICALL __stdcall

typedef long jint;
typedef __int64 jlong;
typedef signed char jbyte;

#endif

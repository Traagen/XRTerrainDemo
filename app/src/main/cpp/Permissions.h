#pragma once
#include <android/native_activity.h>

// Android runtime permissions, reached through JNI because the app has no Java code.
bool hasPermission(ANativeActivity* activity, const char* permission);
// Shows the system prompt. The answer arrives as a change in hasPermission() after the app resumes.
void requestPermission(ANativeActivity* activity, const char* permission);
// True once the user has chosen "Don't allow", as opposed to never having answered. Android also
// reports false if it has stopped showing the prompt, so limit how often you ask.
bool wasPermissionDeclined(ANativeActivity* activity, const char* permission);

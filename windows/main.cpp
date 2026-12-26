#include "WindowsApp.h"
#include <cstdarg>
#include <cstdio>

namespace {
void print(const char* format, va_list values, char (&text)[1024]) {
    vsnprintf(text, sizeof(text), format, values);
    OutputDebugStringA(text);
    OutputDebugStringA("\n");
    printf("%s\n", text);
    fflush(stdout);
}
}

void logLine(const char* format, ...) {
    char text[1024];
    va_list values;
    va_start(values, format);
    print(format, values, text);
    va_end(values);
}

void fatal(const char* format, ...) {
    char text[1024];
    va_list values;
    va_start(values, format);
    print(format, values, text);
    va_end(values);
    MessageBoxA(nullptr, text, "Terrain Demo", MB_ICONERROR);
    std::abort();
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WindowsApp(instance).run();
    return 0;
}

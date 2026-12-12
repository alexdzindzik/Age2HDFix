#include "logger.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <windows.h>

namespace Age2HDFix::Logger {

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
bool g_enabled = false;
int g_level = 2;

void WriteLog(int level, const char* tag, const char* fmt, va_list args) {
    if (!g_enabled || level > g_level) {
        return;
    }

    char message[2048];
    vsnprintf(message, sizeof(message), fmt, args);
    message[sizeof(message) - 1] = '\0';

    SYSTEMTIME st{};
    GetLocalTime(&st);

    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_file) {
        return;
    }

    fprintf(g_file, "[%02u:%02u:%02u.%03u] [%s] %s\n",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            tag, message);
    fflush(g_file);
}

} // namespace

void Init(const std::wstring& logPath, bool enabled, int level) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) {
        fclose(g_file);
        g_file = nullptr;
    }

    g_enabled = enabled;
    g_level = level;

    if (!g_enabled || logPath.empty()) {
        return;
    }

    g_file = _wfopen(logPath.c_str(), L"wt");
    if (g_file) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fprintf(g_file, "=== Age2HDFix log started %04u-%02u-%02u %02u:%02u:%02u ===\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        fflush(g_file);
    }
}

void Shutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) {
        fprintf(g_file, "=== Age2HDFix log closed ===\n");
        fflush(g_file);
        fclose(g_file);
        g_file = nullptr;
    }
    g_enabled = false;
}

void Error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog(0, "ERROR", fmt, args);
    va_end(args);
}

void Warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog(1, "WARN ", fmt, args);
    va_end(args);
}

void Info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog(2, "INFO ", fmt, args);
    va_end(args);
}

void Debug(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog(3, "DEBUG", fmt, args);
    va_end(args);
}

std::string WideToUtf8(const wchar_t* wide) {
    if (!wide || !*wide) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace Age2HDFix::Logger

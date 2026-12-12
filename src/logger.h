#pragma once

#include <string>

namespace Age2HDFix::Logger {

void Init(const std::wstring& logPath, bool enabled, int level);
void Shutdown();

void Error(const char* fmt, ...);
void Warn(const char* fmt, ...);
void Info(const char* fmt, ...);
void Debug(const char* fmt, ...);

std::string WideToUtf8(const wchar_t* wide);

} // namespace Age2HDFix::Logger

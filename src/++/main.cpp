#include "core.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using aarforge::SelectorAction;

#ifdef _WIN32
int isatty(int descriptor) {
    return _isatty(descriptor);
}

int getpid() {
    return _getpid();
}
#else
using NativeProcessId = pid_t;
#endif

#ifndef AARFORGE_VERSION
#define AARFORGE_VERSION "1.0.0"
#endif

namespace {

constexpr const char* kDefaultModel = "huihui-ai/Llama-3.2-3B-Instruct-abliterated";
constexpr const char* kDefaultSystemPrompt = "You are a helpful assistant trained with AarForge.";
constexpr const char* kUnslothVersion = "2026.11.4";
constexpr const char* kColorReset = "\033[0m";
constexpr const char* kColorBold = "\033[1m";
constexpr const char* kYaleBlue = "\033[38;2;38;79;106m";
constexpr const char* kJetBlackBackground = "\033[48;2;35;44;51m";
constexpr const char* kSeagrass = "\033[38;2;62;148;121m";
constexpr const char* kPaleSlate = "\033[38;2;187;195;201m";
constexpr const char* kCarbonBlackBackground = "\033[48;2;26;32;37m";

struct ProcessResult {
    int status = -1;
    std::string output;
};

std::string trim(std::string value);

#ifdef _WIN32
struct WindowsEnvironmentLess {
    bool operator()(const std::wstring& left, const std::wstring& right) const {
        return _wcsicmp(left.c_str(), right.c_str()) < 0;
    }
};

std::wstring wide(const std::string& value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0);
    if (size == 0) throw std::runtime_error("Invalid UTF-8 passed to a Windows process.");
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), result.data(), size) != size) {
        throw std::runtime_error("Could not convert a process argument to UTF-16.");
    }
    return result;
}

std::string narrow(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (size == 0) throw std::runtime_error("Could not convert a Windows path to UTF-8.");
    std::string result(static_cast<std::size_t>(size), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), result.data(), size, nullptr, nullptr) != size) {
        throw std::runtime_error("Could not convert a Windows path to UTF-8.");
    }
    return result;
}

std::string pathText(const fs::path& path) {
    return narrow(path.native());
}

fs::path pathFromText(const std::string& value) {
    return fs::path(wide(value));
}

std::string windowsError(DWORD error) {
    wchar_t* message = nullptr;
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                                          FORMAT_MESSAGE_FROM_SYSTEM |
                                          FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr, error, 0,
                                      reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    std::string result = size && message ? narrow(message) : "Windows error " + std::to_string(error);
    if (message) LocalFree(message);
    return trim(std::move(result));
}

std::wstring quoteWindowsArgument(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) return argument;
    std::wstring result = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
        } else if (character == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
            backslashes = 0;
        } else {
            result.append(backslashes, L'\\');
            backslashes = 0;
            result.push_back(character);
        }
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

std::vector<wchar_t> windowsEnvironmentBlock(
    const std::map<std::string, std::string>& overrides) {
    std::map<std::wstring, std::wstring, WindowsEnvironmentLess> values;
    LPWCH environment = GetEnvironmentStringsW();
    if (!environment) throw std::runtime_error("Could not read the Windows environment.");
    for (const wchar_t* entry = environment; *entry; entry += std::wcslen(entry) + 1) {
        const std::wstring item(entry);
        const std::size_t separator = item.find(L'=', item.starts_with(L'=') ? 1 : 0);
        if (separator == std::wstring::npos) continue;
        values[item.substr(0, separator)] = item.substr(separator + 1);
    }
    FreeEnvironmentStringsW(environment);
    const auto deprecatedAllocator = values.find(L"PYTORCH_CUDA_ALLOC_CONF");
    if (deprecatedAllocator != values.end()) {
        if (values.find(L"PYTORCH_ALLOC_CONF") == values.end())
            values[L"PYTORCH_ALLOC_CONF"] = deprecatedAllocator->second;
        values.erase(deprecatedAllocator);
    }
    values[L"PYTHONUNBUFFERED"] = L"1";
    values[L"PYTHONUTF8"] = L"1";
    for (const auto& [key, value] : overrides) {
        values[wide(key)] = wide(value);
    }
    std::vector<wchar_t> block;
    for (const auto& [key, value] : values) {
        block.insert(block.end(), key.begin(), key.end());
        block.push_back(L'=');
        block.insert(block.end(), value.begin(), value.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    if (values.empty()) block.push_back(L'\0');
    return block;
}
#else
std::string pathText(const fs::path& path) {
    return path.string();
}

fs::path pathFromText(const std::string& value) {
    return fs::path(value);
}
#endif

bool colorEnabled(int fileDescriptor) {
#ifdef _WIN32
    return std::getenv("NO_COLOR") == nullptr && isatty(fileDescriptor);
#else
    const char* terminal = std::getenv("TERM");
    return std::getenv("NO_COLOR") == nullptr && isatty(fileDescriptor) &&
           terminal && *terminal && std::string(terminal) != "dumb";
#endif
}

std::string paint(const std::string& text, const std::string& style, int fileDescriptor = STDOUT_FILENO) {
    if (!colorEnabled(fileDescriptor)) return text;
    return std::string(style) + text + kColorReset;
}

void showSplash(const fs::path& executable) {
    if (!colorEnabled(STDOUT_FILENO)) return;
    const fs::path executableDirectory = fs::canonical(executable).parent_path();
    const std::array<fs::path, 2> candidates{
        executableDirectory / "assets" / "ascii-logo.ans",
        executableDirectory / "AarForge" / "assets" / "ascii-logo.ans",
    };
    for (const auto& candidate : candidates) {
        if (!fs::is_regular_file(candidate)) continue;
        std::ifstream splash(candidate, std::ios::binary);
        if (!splash) throw std::runtime_error("Cannot read splash image: " + pathText(candidate));
        std::cout << splash.rdbuf();
        if (!std::cout) throw std::runtime_error("Could not display splash image.");
        std::cout.flush();
        return;
    }
}

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string expandHome(std::string value) {
    if (value == "~" || value.rfind("~/", 0) == 0
#ifdef _WIN32
        || value.rfind("~\\", 0) == 0
#endif
    ) {
#ifdef _WIN32
        std::vector<wchar_t> home(32768);
        const DWORD length = GetEnvironmentVariableW(L"USERPROFILE", home.data(),
                                                      static_cast<DWORD>(home.size()));
        if (length == 0 || length >= home.size()) return value;
        fs::path expanded(std::wstring(home.data(), length));
        if (value.size() > 1) {
            std::size_t separator = 1;
            if (value[1] == '/' || value[1] == '\\') separator = 2;
            expanded /= pathFromText(value.substr(separator));
        }
        return pathText(expanded);
#else
        const char* home = std::getenv("HOME");
        if (home) return std::string(home) + value.substr(1);
#endif
    }
    return value;
}

bool readableFile(const fs::path& path) {
    std::error_code error;
    if (!fs::is_regular_file(path, error) || error) return false;
    std::ifstream stream(path, std::ios::binary);
    return static_cast<bool>(stream);
}

bool executableFile(const fs::path& path) {
#ifdef _WIN32
    std::error_code error;
    return fs::is_regular_file(path, error) && !error;
#else
    return access(path.c_str(), X_OK) == 0;
#endif
}

void setEnvironmentVariable(const std::string& name, const std::string& value) {
#ifdef _WIN32
    if (!SetEnvironmentVariableW(wide(name).c_str(), wide(value).c_str()))
        throw std::runtime_error("Could not update the " + name + " environment variable: " +
                                 windowsError(GetLastError()));
#else
    if (setenv(name.c_str(), value.c_str(), 1) != 0)
        throw std::runtime_error("Could not update the " + name + " environment variable: " +
                                 std::string(std::strerror(errno)));
#endif
}

void prependPath(const fs::path& directory) {
#ifdef _WIN32
    const DWORD size = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    std::wstring current;
    if (size > 0) {
        std::vector<wchar_t> buffer(size);
        const DWORD length = GetEnvironmentVariableW(L"PATH", buffer.data(), size);
        if (length == 0 || length >= size)
            throw std::runtime_error("Could not read the Windows PATH.");
        current.assign(buffer.data(), length);
    }
    setEnvironmentVariable("PATH", pathText(directory) + ";" + narrow(current));
#else
    const char* current = std::getenv("PATH");
    setEnvironmentVariable("PATH", pathText(directory) + ":" + (current ? current : ""));
#endif
}

void section(const std::string& title) {
    const std::string heading = " AarForge / " + title + " ";
    const std::size_t width = std::max<std::size_t>(56, heading.size());
    std::cout << '\n' << paint("+", kSeagrass)
              << paint(heading, std::string(kColorBold) + kPaleSlate + "\033[48;2;38;79;106m")
              << paint(std::string(width - heading.size(), '-') + "+", kSeagrass) << '\n'
              << paint("+" + std::string(width, '-') + "+", kSeagrass) << '\n';
}

void info(const std::string& message) {
    std::cout << paint("[INFO]", std::string(kColorBold) + kPaleSlate + kYaleBlue) << ' '
              << paint(message, kPaleSlate) << '\n';
}
void notice(const std::string& message) {
    std::cout << paint("[NOTICE]", std::string(kColorBold) + kPaleSlate + kYaleBlue) << ' '
              << paint(message, kPaleSlate) << '\n';
}
void success(const std::string& message) {
    std::cout << paint("[OK]", std::string(kColorBold) + kSeagrass) << ' '
              << paint(message, kPaleSlate) << '\n';
}
void warn(const std::string& message) {
    std::cerr << paint("[WARN]", std::string(kColorBold) + kPaleSlate + kJetBlackBackground,
                       STDERR_FILENO)
              << ' ' << paint(message, kPaleSlate, STDERR_FILENO) << '\n';
}

std::string readLine(const std::string& prompt) {
    constexpr const char* marker = "? ";
    if (prompt.rfind(marker, 0) == 0) {
        std::cout << paint(marker, std::string(kColorBold) + kSeagrass)
                  << paint(prompt.substr(2), kPaleSlate);
    } else {
        std::cout << paint(prompt, kPaleSlate);
    }
    std::cout.flush();
    std::string result;
    if (!std::getline(std::cin, result)) throw std::runtime_error("Input ended unexpectedly.");
    return trim(result);
}

bool confirm(const std::string& prompt, bool defaultYes = false) {
    for (;;) {
        const std::string answer = lower(readLine("? " + prompt + (defaultYes ? " [Y/n] " : " [y/N] ")));
        if (answer.empty()) return defaultYes;
        if (answer == "y" || answer == "yes") return true;
        if (answer == "n" || answer == "no") return false;
        info("Please answer y or n.");
    }
}

std::string promptValue(const std::string& prompt, const std::string& defaultValue) {
    const std::string value = readLine("? " + prompt + " [" + defaultValue + "]: ");
    return value.empty() ? defaultValue : value;
}

class SelectorDisplay {
public:
    SelectorDisplay() {
        const char* terminal = std::getenv("TERM");
        interactive_ = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) &&
                       terminal && *terminal && std::string(terminal) != "dumb";
    }

    void beginFrame() {
        if (!interactive_) return;
        if (anchored_) std::cout << "\033[u\033[J";
        else {
            std::cout << "\033[s";
            anchored_ = true;
        }
        std::cout.flush();
    }

    void finish() {
        if (!interactive_ || !anchored_) return;
        std::cout << "\033[u\033[J";
        std::cout.flush();
        anchored_ = false;
    }

private:
    bool interactive_ = false;
    bool anchored_ = false;
};

void ensurePermissions(const fs::path& path, fs::perms permissions) {
#ifdef _WIN32
    static_cast<void>(path);
    static_cast<void>(permissions);
#else
    std::error_code error;
    fs::permissions(path, permissions, fs::perm_options::replace, error);
    if (error) throw std::runtime_error("Cannot set permissions on " + pathText(path) + ": " + error.message());
#endif
}

std::vector<fs::path> sortedDirectories(const fs::path& root) {
    std::vector<fs::path> result;
    std::error_code error;
    if (!fs::is_directory(root, error)) return result;
    for (const auto& entry : fs::directory_iterator(root, error)) {
        if (error) break;
        if (entry.is_directory(error) && !entry.is_symlink(error)) result.push_back(entry.path());
    }
    std::sort(result.begin(), result.end(), [](const fs::path& left, const fs::path& right) {
        return pathText(left.filename()) < pathText(right.filename());
    });
    return result;
}

bool numericName(const std::string& value) {
    return !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return std::isdigit(ch);
    });
}

bool validModelName(const std::string& value) {
    static const std::regex pattern("^[a-z0-9][a-z0-9._-]{0,63}$");
    return std::regex_match(value, pattern);
}

std::string timestampUtc() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    std::ostringstream stream;
    stream << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return stream.str();
}

class EventLog {
public:
    EventLog(fs::path path, std::string runCode)
        : path_(std::move(path)), runCode_(std::move(runCode)) {}

    void write(const std::string& stage, const std::string& severity, const std::string& message) {
        std::ofstream stream(path_, std::ios::app);
        if (!stream) throw std::runtime_error("Cannot write event log: " + pathText(path_));
        stream << "{\"timestamp\":\"" << aarforge::jsonEscape(timestampUtc())
               << "\",\"run_code\":\"" << aarforge::jsonEscape(runCode_)
               << "\",\"stage\":\"" << aarforge::jsonEscape(stage)
               << "\",\"severity\":\"" << aarforge::jsonEscape(severity)
               << "\",\"message\":\"" << aarforge::jsonEscape(message) << "\"}\n";
        if (!stream) throw std::runtime_error("Failed writing event log: " + pathText(path_));
    }

private:
    fs::path path_;
    std::string runCode_;
};

ProcessResult runProgram(const std::vector<std::string>& arguments,
                         const std::map<std::string, std::string>& environment = {},
                         EventLog* log = nullptr, const std::string& stage = {},
                         bool display = true) {
    if (arguments.empty()) throw std::runtime_error("Cannot start an empty command.");
#ifdef _WIN32
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readHandle = nullptr;
    HANDLE writeHandle = nullptr;
    if (!CreatePipe(&readHandle, &writeHandle, &security, 0))
        throw std::runtime_error("Cannot create subprocess pipe: " + windowsError(GetLastError()));
    if (!SetHandleInformation(readHandle, HANDLE_FLAG_INHERIT, 0)) {
        const DWORD error = GetLastError();
        CloseHandle(readHandle);
        CloseHandle(writeHandle);
        throw std::runtime_error("Cannot configure subprocess pipe: " + windowsError(error));
    }

    std::wstring commandLine;
    for (const auto& argument : arguments) {
        if (!commandLine.empty()) commandLine.push_back(L' ');
        commandLine += quoteWindowsArgument(wide(argument));
    }
    std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');
    auto environmentBlock = windowsEnvironmentBlock(environment);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = writeHandle;
    startup.hStdError = writeHandle;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, mutableCommandLine.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                        environmentBlock.data(), nullptr, &startup, &process)) {
        const DWORD error = GetLastError();
        CloseHandle(readHandle);
        CloseHandle(writeHandle);
        throw std::runtime_error("Could not start " + arguments[0] + ": " + windowsError(error));
    }
    CloseHandle(writeHandle);
    auto stopAndCloseProcess = [&]() {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, INFINITE);
        CloseHandle(readHandle);
        CloseHandle(process.hProcess);
        CloseHandle(process.hThread);
    };
#else
    int descriptors[2];
    if (pipe(descriptors) != 0) throw std::runtime_error("Cannot create subprocess pipe: " + std::string(std::strerror(errno)));
    const pid_t child = fork();
    if (child < 0) {
        close(descriptors[0]);
        close(descriptors[1]);
        throw std::runtime_error("Cannot start subprocess: " + std::string(std::strerror(errno)));
    }
    if (child == 0) {
        close(descriptors[0]);
        dup2(descriptors[1], STDOUT_FILENO);
        dup2(descriptors[1], STDERR_FILENO);
        close(descriptors[1]);
        setenv("PYTHONUNBUFFERED", "1", 1);
        for (const auto& [key, value] : environment) setenv(key.c_str(), value.c_str(), 1);
        std::vector<char*> argv;
        argv.reserve(arguments.size() + 1);
        for (const auto& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        const std::string error = "Could not execute " + arguments[0] + ": " + std::strerror(errno) + "\n";
        write(STDERR_FILENO, error.data(), error.size());
        _exit(127);
    }
    close(descriptors[1]);
#endif
    ProcessResult result;
    std::string pending;
    std::array<char, 4096> buffer{};
    const bool heartbeatEnabled = log &&
        (stage == "train" || stage == "export" || stage == "training" || stage == "gguf-export");
    const auto heartbeatInterval = std::chrono::seconds(30);
    auto lastVisibleOutput = std::chrono::steady_clock::now();
    bool progressLineActive = false;
    auto finishProgressLine = [&]() {
        if (!progressLineActive) return;
        std::cout << '\n';
        std::cout.flush();
        progressLineActive = false;
    };
    auto recordLine = [&](const std::string& line) {
        if (line.empty()) return;
        if (log) {
            std::string severity = "INFO";
            static const std::regex errorPattern(
                R"(\b(ERROR|FAIL|FAILURE|FAILED|EXCEPTION|TRACEBACK)\b)", std::regex_constants::icase);
            static const std::regex warningPattern(R"(\b(WARNING|WARN)\b)", std::regex_constants::icase);
            if (line.find("Cache check failed: tokenizer.model not found in local cache.") != std::string::npos) {
                severity = "INFO";
            } else if (std::regex_search(line, warningPattern)) {
                severity = "WARN";
            } else if (std::regex_search(line, errorPattern)) {
                severity = "ERROR";
            }
            log->write(stage, severity, line);
        }
        if (!display) return;
        if (!log) {
            std::cout << line << '\n';
            return;
        }
        if (!aarforge::shouldDisplayLiveOutput(stage, line)) return;
        if (aarforge::isProgressOutput(line)) {
            if (isatty(STDOUT_FILENO)) {
                std::cout << "\033[2K\r" << line;
                progressLineActive = true;
            } else {
                std::cout << line << '\n';
            }
            std::cout.flush();
        } else {
            finishProgressLine();
            std::cout << line << '\n';
            std::cout.flush();
        }
        lastVisibleOutput = std::chrono::steady_clock::now();
    };
    auto emitHeartbeat = [&]() {
        finishProgressLine();
        std::string visibleStage = stage;
        if (visibleStage == "train") visibleStage = "training";
        else if (visibleStage == "export") visibleStage = "gguf-export";
        std::replace(visibleStage.begin(), visibleStage.end(), '-', ' ');
        const std::string noticeMessage = "Still working on " + visibleStage +
            "; detailed output is being saved to the run log.";
        if (log) log->write(stage, "INFO", "[NOTICE] " + noticeMessage);
        if (display) {
            notice(noticeMessage);
            std::cout.flush();
        }
        lastVisibleOutput = std::chrono::steady_clock::now();
    };

    auto consumeOutput = [&](std::size_t count) {
        pending.append(buffer.data(), count);
        for (;;) {
            const auto newline = pending.find('\n');
            const auto carriageReturn = pending.find('\r');
            if (newline == std::string::npos && carriageReturn == std::string::npos) break;
            const bool carriageSeparated = carriageReturn != std::string::npos &&
                (newline == std::string::npos || carriageReturn < newline);
            const std::size_t separator = carriageSeparated ? carriageReturn : newline;
            const std::string line = pending.substr(0, separator);
            recordLine(line);
            result.output += line;
            result.output.push_back(carriageSeparated ? '\r' : '\n');
            pending.erase(0, separator + 1);
            if (carriageSeparated && !pending.empty() && pending.front() == '\n') {
                result.output.push_back('\n');
                pending.erase(0, 1);
            }
        }
    };

#ifdef _WIN32
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(readHandle, nullptr, 0, nullptr, &available, nullptr)) {
            const DWORD error = GetLastError();
            if (error == ERROR_BROKEN_PIPE) break;
            stopAndCloseProcess();
            throw std::runtime_error("Error waiting for subprocess output: " + windowsError(error));
        }
        if (available > 0) {
            DWORD count = 0;
            const DWORD requested = static_cast<DWORD>(
                std::min<std::size_t>(buffer.size(), available));
            if (!ReadFile(readHandle, buffer.data(), requested, &count, nullptr)) {
                const DWORD error = GetLastError();
                if (error == ERROR_BROKEN_PIPE) break;
                stopAndCloseProcess();
                throw std::runtime_error("Error reading subprocess output: " + windowsError(error));
            }
            if (count == 0) break;
            consumeOutput(count);
            continue;
        }
        if (heartbeatEnabled) {
            const auto elapsed = std::chrono::steady_clock::now() - lastVisibleOutput;
            if (elapsed >= heartbeatInterval) {
                emitHeartbeat();
                continue;
            }
        }
        const DWORD waitStatus = WaitForSingleObject(process.hProcess, 0);
        if (waitStatus == WAIT_OBJECT_0) break;
        if (waitStatus == WAIT_FAILED) {
            const DWORD error = GetLastError();
            stopAndCloseProcess();
            throw std::runtime_error("Could not monitor subprocess: " + windowsError(error));
        }
        Sleep(50);
    }
    CloseHandle(readHandle);
    if (!pending.empty()) {
        result.output += pending;
        recordLine(pending);
    }
    finishProgressLine();
    DWORD exitCode = 1;
    if (WaitForSingleObject(process.hProcess, INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.hProcess, &exitCode)) {
        const DWORD error = GetLastError();
        CloseHandle(process.hProcess);
        CloseHandle(process.hThread);
        throw std::runtime_error("Could not wait for subprocess: " + windowsError(error));
    }
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    result.status = static_cast<int>(exitCode);
#else
    for (;;) {
        int timeout = -1;
        if (heartbeatEnabled) {
            const auto elapsed = std::chrono::steady_clock::now() - lastVisibleOutput;
            const auto remaining = heartbeatInterval -
                std::chrono::duration_cast<std::chrono::seconds>(elapsed);
            timeout = static_cast<int>(std::max(std::chrono::seconds::zero(), remaining).count() * 1000);
        }
        pollfd outputDescriptor{descriptors[0], POLLIN | POLLHUP, 0};
        const int ready = poll(&outputDescriptor, 1, timeout);
        if (ready == 0) {
            emitHeartbeat();
            continue;
        }
        if (ready < 0) {
            if (errno == EINTR) continue;
            close(descriptors[0]);
            throw std::runtime_error("Error waiting for subprocess output: " + std::string(std::strerror(errno)));
        }
        const ssize_t count = read(descriptors[0], buffer.data(), buffer.size());
        if (count == 0) break;
        if (count < 0) {
            if (errno == EINTR) continue;
            close(descriptors[0]);
            throw std::runtime_error("Error reading subprocess output: " + std::string(std::strerror(errno)));
        }
        consumeOutput(static_cast<std::size_t>(count));
    }
    close(descriptors[0]);
    if (!pending.empty()) {
        result.output += pending;
        recordLine(pending);
    }
    finishProgressLine();
    int waitStatus = 0;
    while (waitpid(child, &waitStatus, 0) < 0) {
        if (errno != EINTR) throw std::runtime_error("Could not wait for subprocess.");
    }
    result.status = WIFEXITED(waitStatus) ? WEXITSTATUS(waitStatus) : 128 + WTERMSIG(waitStatus);
#endif
    return result;
}

std::optional<fs::path> findExecutable(const std::string& name) {
#ifdef _WIN32
    const DWORD pathSize = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (pathSize == 0) return std::nullopt;
    std::wstring pathValue(pathSize, L'\0');
    const DWORD pathLength = GetEnvironmentVariableW(L"PATH", pathValue.data(), pathSize);
    if (pathLength == 0 || pathLength >= pathSize) return std::nullopt;
    pathValue.resize(pathLength);
    std::wstringstream paths(pathValue);
    std::wstring part;
#else
    const char* pathValue = std::getenv("PATH");
    if (!pathValue) return std::nullopt;
    std::stringstream paths(pathValue);
    std::string part;
#endif
#ifdef _WIN32
    const bool hasExtension = pathFromText(name).has_extension();
    const std::array<std::string, 4> extensions{".exe", ".cmd", ".bat", ".com"};
    while (std::getline(paths, part, L';')) {
        const fs::path directory = part.empty() ? fs::path(".") : fs::path(part);
        std::vector<fs::path> candidates{directory / pathFromText(name)};
        if (!hasExtension) {
            for (const auto& extension : extensions) {
                candidates.push_back(directory / pathFromText(name + extension));
            }
        }
        for (const auto& candidate : candidates) {
            std::error_code error;
            if (fs::is_regular_file(candidate, error) && !error) {
                return fs::absolute(candidate);
            }
        }
    }
#else
    while (std::getline(paths, part, ':')) {
        const fs::path candidate = fs::path(part.empty() ? "." : part) / name;
        if (access(candidate.c_str(), X_OK) == 0) return fs::absolute(candidate);
    }
#endif
    return std::nullopt;
}

ProcessResult captured(const std::vector<std::string>& args) {
    return runProgram(args, {}, nullptr, {}, false);
}

std::map<std::string, std::string> loadSettings(const fs::path& path) {
    if (!fs::exists(path)) return {};
    std::ifstream stream(path);
    if (!stream) throw std::runtime_error("Cannot read settings: " + pathText(path));
    std::ostringstream contents;
    contents << stream.rdbuf();
    return aarforge::parseSettingsJson(contents.str());
}

std::string setting(const std::map<std::string, std::string>& values,
                    const std::string& key, const std::string& fallback) {
    const auto found = values.find(key);
    return found == values.end() || found->second.empty() ? fallback : found->second;
}

void writeSettings(const fs::path& path, const std::map<std::string, std::string>& values) {
    fs::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::trunc);
        if (!stream) throw std::runtime_error("Cannot write settings: " + pathText(temporary));
        stream << "{\n";
        std::size_t index = 0;
        for (const auto& [key, value] : values) {
            stream << "  \"" << aarforge::jsonEscape(key) << "\": \""
                   << aarforge::jsonEscape(value) << "\"";
            if (++index != values.size()) stream << ',';
            stream << '\n';
        }
        stream << "}\n";
        if (!stream) throw std::runtime_error("Failed writing settings: " + pathText(temporary));
    }
#ifdef _WIN32
    if (!MoveFileExW(temporary.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("Cannot atomically replace settings: " + windowsError(GetLastError()));
    }
#else
    fs::rename(temporary, path);
#endif
    ensurePermissions(path, fs::perms::owner_read | fs::perms::owner_write);
}

bool hasRuns(const fs::path& modelDir) {
    for (const auto& entry : sortedDirectories(modelDir)) {
        if (numericName(entry.filename().string())) return true;
    }
    return false;
}

std::vector<std::string> savedModels(const fs::path& runsRoot) {
    std::vector<std::string> models;
    for (const auto& directory : sortedDirectories(runsRoot)) {
        if (validModelName(directory.filename().string()) && hasRuns(directory)) {
            models.push_back(directory.filename().string());
        }
    }
    return models;
}

std::string chooseModel(const fs::path& runsRoot, const std::string& defaultName) {
    const auto models = savedModels(runsRoot);
    section("Step 1 of 5 | Model");
    if (models.empty()) {
        info("Choose a short name for this model's saved runs.");
    } else {
        info("Choose a saved model, or select n to start a new one.");
        for (std::size_t index = 0; index < models.size(); ++index) {
            std::cout << paint("  " + std::to_string(index + 1) + ")", kSeagrass)
                      << ' ' << paint(models[index], kPaleSlate) << '\n';
        }
        std::cout << ' ' << paint("n)", kSeagrass) << ' '
                  << paint("Train a different model", kPaleSlate) << '\n';
        const std::string choice = readLine("? Choose a model number or n: ");
        if (choice != "n" && choice != "N" && choice != "new") {
            try {
                const auto index = std::stoul(choice);
                if (index >= 1 && index <= models.size()) return models[index - 1];
            } catch (...) {
            }
            info("Invalid selection; enter a new model name.");
        }
    }
    for (;;) {
        const std::string candidate = promptValue("New model name (letters, numbers, . _ -)", defaultName);
        if (!validModelName(candidate)) {
            info("Use 1-64 lowercase letters/digits and . _ -; first character must be alphanumeric.");
        } else if (std::find(models.begin(), models.end(), candidate) != models.end()) {
            info("That model already exists. Select it from the list.");
        } else {
            return candidate;
        }
    }
}

std::vector<SelectorAction> workspaceActions(const std::string& input, std::size_t directoryCount) {
    if (input.size() > 1 && std::all_of(input.begin(), input.end(), [](unsigned char ch) {
            return std::isdigit(ch);
        })) {
        try {
            const auto number = std::stoul(input);
            if (number > 9 && number <= directoryCount) {
                return {{'d', std::to_string(number)}};
            }
        } catch (...) {
        }
    }
    return aarforge::parseWorkspaceSequence(input);
}

fs::path chooseWorkspaceDirectory() {
    fs::path current = fs::current_path();
    std::vector<SelectorAction> pending;
    std::string status;
    SelectorDisplay display;
    while (true) {
        display.beginFrame();
        section("Choose workspace");
        std::cout << paint("Enter a folder number to open it. Choose 0 to use this folder.", kPaleSlate) << '\n';
        std::cout << paint("Current folder: ", kYaleBlue) << paint(pathText(current), kPaleSlate) << '\n'
                  << ' ' << paint("0)", kSeagrass) << ' ' << paint("Use this directory", kPaleSlate) << '\n'
                  << ' ' << paint("u)", kSeagrass) << ' ' << paint("Go to parent directory", kPaleSlate) << '\n'
                  << ' ' << paint("n)", kSeagrass) << ' ' << paint("Create a new folder here", kPaleSlate) << '\n'
                  << ' ' << paint("m)", kSeagrass) << ' ' << paint("Enter a path manually", kPaleSlate) << '\n';
        auto directories = sortedDirectories(current);
        directories.erase(std::remove_if(directories.begin(), directories.end(), [](const fs::path& path) {
            return path.filename() == "unsloth_compiled_cache";
        }), directories.end());
        for (std::size_t index = 0; index < directories.size(); ++index) {
            std::cout << paint("  " + std::to_string(index + 1) + ")", kSeagrass)
                      << ' ' << paint(pathText(directories[index].filename()) + "/", kPaleSlate) << '\n';
        }
        if (!status.empty()) {
            info(status);
            status.clear();
        }
        if (pending.empty()) {
            const auto input = readLine("? Folder number, 0, u, n, or m: ");
            if (input.size() == 1 && (input == "n" || input == "N")) {
                const std::string name = readLine("? New folder name: ");
                if (name.empty()) { status = "Folder name cannot be empty."; continue; }
                current /= pathFromText(name);
                fs::create_directories(current);
                display.finish();
                return fs::canonical(current);
            }
            if (input.size() == 1 && (input == "m" || input == "M")) {
                const fs::path path = pathFromText(expandHome(readLine("? Workspace path: ")));
                if (path.empty()) { status = "No path entered."; continue; }
                fs::create_directories(path);
                display.finish();
                return fs::canonical(path);
            }
            pending = workspaceActions(input, directories.size());
            if (pending.empty()) { status = "Invalid selection."; continue; }
        }
        const SelectorAction action = pending.front();
        pending.erase(pending.begin());
        if (action.kind == 'u') {
            const fs::path parent = current.parent_path();
            if (parent == current) status = "Already at the filesystem root.";
            else current = parent;
        } else if (action.value == "0") {
            display.finish();
            return fs::canonical(current);
        } else {
            const auto index = static_cast<std::size_t>(std::stoul(action.value));
            if (index == 0 || index > directories.size()) {
                status = "Folder selection is not available here.";
                pending.clear();
                continue;
            }
            current = directories[index - 1];
        }
    }
}

fs::path chooseDataset() {
    fs::path current = fs::current_path();
    std::vector<SelectorAction> pending;
    std::string status;
    SelectorDisplay display;
    while (true) {
        display.beginFrame();
        section("Browse datasets");
        std::cout << paint("Folders open when selected; JSONL files are selected for training.", kPaleSlate) << '\n';
        std::cout << paint("Current folder: ", kYaleBlue) << paint(pathText(current), kPaleSlate) << '\n'
                  << ' ' << paint("0)", kSeagrass) << ' '
                  << paint("Enter a dataset path manually", kPaleSlate) << '\n'
                  << ' ' << paint("u)", kSeagrass) << ' ' << paint("Go to parent directory", kPaleSlate) << '\n';
        const auto directories = sortedDirectories(current);
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(current)) {
            std::error_code error;
            if (!entry.is_regular_file(error)) continue;
            auto extension = lower(entry.path().extension().string());
            if (extension == ".jsonl" && readableFile(entry.path())) files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (std::size_t index = 0; index < directories.size(); ++index)
            std::cout << ' ' << paint(std::to_string(index + 1) + ")", kSeagrass)
                      << ' ' << paint("[folder] " + pathText(directories[index].filename()) + "/", kPaleSlate) << '\n';
        for (std::size_t index = 0; index < files.size(); ++index)
            std::cout << ' ' << paint(std::to_string(directories.size() + index + 1) + ")", kSeagrass)
                      << ' ' << paint("[dataset] " + pathText(files[index].filename()), kPaleSlate) << '\n';
        if (!status.empty()) {
            info(status);
            status.clear();
        }
        if (pending.empty()) {
            const auto input = readLine("? Number to open/select, u to go up, or 0 for a path: ");
            const bool numeric = !input.empty() &&
                std::all_of(input.begin(), input.end(), [](unsigned char ch) {
                    return std::isdigit(ch);
                });
            if (numeric) {
                pending = aarforge::parseDatasetNumber(input, directories.size(), files.size());
                if (pending.empty()) {
                    status = "Choose one of the numbers shown above.";
                    continue;
                }
            } else {
                pending = aarforge::parseDatasetSequence(input);
            }
            if (pending.empty()) { status = "Invalid selection."; continue; }
        }
        const SelectorAction action = pending.front();
        pending.erase(pending.begin());
        if (action.kind == 'u') {
            current = current.parent_path();
        } else if (action.kind == 'd') {
            const auto index = static_cast<std::size_t>(std::stoul(action.value));
            if (index == 0 || index > directories.size()) {
                status = "Folder selection is not available here.";
                pending.clear();
            } else {
                current = directories[index - 1];
            }
        } else if (action.kind == 'f') {
            const auto index = static_cast<std::size_t>(std::stoul(action.value));
            if (index == 0 || index > files.size() || !pending.empty()) {
                status = "File selection is invalid or has trailing actions.";
                pending.clear();
            } else {
                display.finish();
                return fs::canonical(files[index - 1]);
            }
        } else if (action.kind == '0') {
            if (!pending.empty()) {
                status = "Manual path selection must be the final action.";
                pending.clear();
                continue;
            }
            const fs::path path = pathFromText(expandHome(readLine("? Dataset path: ")));
            if (!fs::is_regular_file(path) || lower(path.extension().string()) != ".jsonl" ||
                !readableFile(path)) {
                status = "Path must be a readable .jsonl file.";
            } else {
                display.finish();
                return fs::canonical(path);
            }
        }
    }
}

std::string askInteger(const std::string& prompt, const std::string& fallback,
                       long minimum, long maximum) {
    for (;;) {
        const std::string value = promptValue(prompt, fallback);
        try {
            std::size_t consumed = 0;
            const long number = std::stol(value, &consumed);
            if (consumed == value.size() && number >= minimum && number <= maximum) return std::to_string(number);
        } catch (...) {
        }
        info("Enter a whole number from " + std::to_string(minimum) + " to " + std::to_string(maximum) + ".");
    }
}

std::string askTemperature(const std::string& fallback) {
    for (;;) {
        const std::string value = promptValue("Ollama temperature (0.0-2.0)", fallback);
        char* end = nullptr;
        const double temperature = std::strtod(value.c_str(), &end);
        if (end == value.c_str() + value.size() && std::isfinite(temperature) &&
            temperature >= 0.0 && temperature <= 2.0) return value;
        info("Temperature must be a finite number between 0.0 and 2.0.");
    }
}

void retainRecentLogs(const fs::path& logRoot, const fs::path& current, std::size_t keep) {
    std::vector<fs::directory_entry> entries;
    for (const auto& entry : fs::directory_iterator(logRoot)) {
        if (entry.is_directory() && !entry.is_symlink() && numericName(entry.path().filename().string()))
            entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
        return left.last_write_time() > right.last_write_time();
    });
    for (std::size_t index = keep; index < entries.size(); ++index) {
        if (entries[index].path() != current) fs::remove_all(entries[index].path());
    }
}

std::string formatRunCode() {
    const auto now = static_cast<std::uint64_t>(
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now())) % 65536;
    return std::to_string(now);
}

void writeReport(const fs::path& path, const std::map<std::string, std::string>& values) {
    std::ofstream stream(path);
    if (!stream) throw std::runtime_error("Cannot write run report: " + pathText(path));
    stream << "{\n";
    std::size_t count = 0;
    for (const auto& [key, value] : values) {
        stream << "  \"" << aarforge::jsonEscape(key) << "\": \"" << aarforge::jsonEscape(value) << "\"";
        if (++count != values.size()) stream << ',';
        stream << '\n';
    }
    stream << "}\n";
}

bool ollamaHas(const fs::path& ollama, const std::string& model) {
    return captured({pathText(ollama), "show", model}).status == 0;
}

std::string deployOllama(const fs::path& runDir, const fs::path& eventPath,
                         const std::string& runCode, const std::string& botName) {
    const auto found = findExecutable("ollama");
    if (!found || captured({found->string(), "list"}).status != 0) {
        warn("Ollama is unavailable. Training and export are complete; deploy later with the generated Modelfile.");
        return "Ollama deployment skipped";
    }
    const fs::path ollama = *found;
    const std::string staging = "aarforge-staging-" + runCode;
    const std::string backup = "aarforge-backup-" + runCode;
    const bool replacing = ollamaHas(ollama, botName);
    const bool allowReplace = !replacing || confirm("Confirm replacement of the existing model?", false);
    if (replacing && !allowReplace)
        warn("Existing Ollama model was preserved; the verified staging model will remain available.");
    if (ollamaHas(ollama, staging)) throw std::runtime_error("Ollama staging name already exists: " + staging);

    EventLog log(eventPath, runCode);
    log.write("ollama-deploy", "INFO", "Creating staging model.");
    auto result = runProgram({pathText(ollama), "create", staging, "-f", pathText(runDir / "Modelfile")},
                             {}, &log, "ollama-deploy");
    if (result.status != 0 || !ollamaHas(ollama, staging)) {
        throw std::runtime_error("Ollama did not create and verify the staging model. Artifacts are preserved.");
    }
    if (replacing && !allowReplace) {
        warn("Staging model '" + staging + "' is ready; existing model was left unchanged.");
        return "Ollama deployment staged; existing model preserved";
    }
    bool oldModelBackedUp = false;
    if (replacing) {
        result = runProgram({pathText(ollama), "cp", botName, backup}, {}, &log, "ollama-backup");
        if (result.status != 0 || !ollamaHas(ollama, backup))
            throw std::runtime_error("Could not verify an Ollama backup; existing model was left untouched.");
        oldModelBackedUp = true;
        result = runProgram({pathText(ollama), "rm", botName}, {}, &log, "ollama-remove");
        if (result.status != 0) throw std::runtime_error("Could not safely remove the previous Ollama model.");
    }
    result = runProgram({pathText(ollama), "cp", staging, botName}, {}, &log, "ollama-promote");
    if (result.status != 0 || !ollamaHas(ollama, botName)) {
        if (oldModelBackedUp) {
            runProgram({pathText(ollama), "cp", backup, botName}, {}, &log, "ollama-restore");
            warn("Promotion failed; a previous model backup remains as '" + backup + "'.");
        }
        throw std::runtime_error("Could not verify final Ollama model promotion.");
    }
    if (oldModelBackedUp) runProgram({pathText(ollama), "rm", backup}, {}, &log, "ollama-remove-backup");
    runProgram({pathText(ollama), "rm", staging}, {}, &log, "ollama-cleanup");
    success("Ollama model deployed: ollama run " + botName);
    return "Ollama deployment successful";
}

bool hasAmdDevice() {
#ifdef _WIN32
    const auto powershell = findExecutable("powershell.exe");
    if (!powershell) return false;
    const auto result = captured({
        pathText(*powershell), "-NoProfile", "-NonInteractive", "-Command",
        "Get-CimInstance Win32_VideoController | Select-Object -ExpandProperty Name"
    });
    const std::string devices = lower(result.output);
    return result.status == 0 &&
           (devices.find("amd") != std::string::npos ||
            devices.find("radeon") != std::string::npos);
#else
    return fs::exists("/dev/kfd");
#endif
}

void requireWindowsExportTools();

int build(const fs::path& workspace) {
    const fs::path appDir = workspace / "AarForge";
    const fs::path settingsPath = appDir / "settings.json";
    const fs::path worker = appDir / "worker.py";
    const fs::path python =
#ifdef _WIN32
        workspace / ".venv" / "Scripts" / "python.exe";
#else
        workspace / ".venv" / "bin" / "python";
#endif
    section("Build | Workspace check");
    info("Workspace: " + pathText(workspace));
    if (!fs::is_regular_file(worker) || !executableFile(python)) {
        throw std::runtime_error("AarForge is not installed in this workspace. Run aarforge-install here, then try again.");
    }
    const auto nvidia = findExecutable("nvidia-smi");
    const bool amdDevice = hasAmdDevice();
    const auto nvidiaProbe = nvidia ?
        captured({pathText(*nvidia), "--query-gpu=name", "--format=csv,noheader"}) : ProcessResult{};
    const bool nvidiaDevice = nvidiaProbe.status == 0 && !trim(nvidiaProbe.output).empty();
    if (!nvidiaDevice && !amdDevice) {
        throw std::runtime_error("No NVIDIA or AMD compute device detected. Use a compatible GPU and driver.");
    }
    const auto runtime = loadSettings(appDir / "runtime.json");
    const std::string accelerator = setting(runtime, "accelerator", nvidiaDevice ? "nvidia" : "amd");
    if (accelerator == "amd") {
        info("AMD GPU detected; verifying ROCm through PyTorch.");
    } else if (nvidiaDevice) {
        info("NVIDIA GPU: " + trim(nvidiaProbe.output));
    } else {
        throw std::runtime_error("The installed NVIDIA backend was selected, but no NVIDIA GPU is available.");
    }

    auto settings = loadSettings(settingsPath);
    fs::create_directories(appDir / "Runs");
    fs::create_directories(appDir / "Logs");
    const std::string botName = chooseModel(appDir / "Runs", setting(settings, "bot_name", "my_custom_bot"));
    const fs::path modelRuns = appDir / "Runs" / botName;
    const fs::path modelLogs = appDir / "Logs" / botName;
    fs::create_directories(modelRuns);
    fs::create_directories(modelLogs);

    std::string datasetValue = setting(settings, "dataset_path", "");
    fs::path dataset;
    std::string baseModel = setting(settings, "base_model", kDefaultModel);
    std::string epochs = setting(settings, "training_epochs", "3");
    std::string steps = setting(settings, "training_steps", "60");
    std::string sequence = setting(settings, "max_seq_length", "2048");
    std::string temperature = setting(settings, "model_temperature", "0.7");
    std::string systemPrompt = setting(settings, "system_prompt", kDefaultSystemPrompt);
    notice("Press Enter to keep any value shown in [brackets]. You can review everything before training starts.");
    while (true) {
        section("Step 2 of 5 | Dataset");
        if (!datasetValue.empty() && readableFile(pathFromText(datasetValue)) &&
            lower(pathFromText(datasetValue).extension().string()) == ".jsonl" &&
            confirm("Reuse the previous dataset (" + datasetValue + ")?", true)) {
            dataset = fs::canonical(pathFromText(datasetValue));
        } else {
            dataset = chooseDataset();
        }
        section("Step 3 of 5 | Base model");
        info("Use a Hugging Face model ID such as org/model, or a local model folder.");
        baseModel = expandHome(promptValue("Hugging Face model ID or local model directory", baseModel));
        if (baseModel.empty() ||
            (baseModel.find('/') == std::string::npos && baseModel.find('\\') == std::string::npos &&
             !fs::is_directory(pathFromText(baseModel))))
            throw std::runtime_error("Base model must be a Hugging Face org/model ID or existing local directory.");
        if (fs::is_directory(pathFromText(baseModel))) baseModel = pathText(fs::canonical(pathFromText(baseModel)));
        section("Step 4 of 5 | Training");
        info("Epochs are dataset passes. Set steps to 0 to train by epochs instead.");
        epochs = askInteger("Number of epochs (1-999999)", epochs, 1, 999999);
        steps = askInteger("Maximum training steps (0=use epochs)", steps, 0, 999999);
        sequence = askInteger("Maximum context length in tokens (128-131072)", sequence, 128, 131072);
        section("Step 5 of 5 | Ollama defaults");
        info("These settings are used when creating the Ollama model after export.");
        temperature = askTemperature(temperature);
        systemPrompt = promptValue("Ollama system prompt", systemPrompt);
        if (systemPrompt.find("\"\"\"") != std::string::npos || systemPrompt.find('\0') != std::string::npos)
            throw std::runtime_error("System prompt cannot contain triple quotes or NUL characters.");

        section("Review");
        std::cout << paint("  Model:     ", kYaleBlue) << paint(botName, kPaleSlate) << '\n'
                  << paint("  Base:      ", kYaleBlue) << paint(baseModel, kPaleSlate) << '\n'
                  << paint("  Dataset:   ", kYaleBlue) << paint(pathText(dataset), kPaleSlate) << '\n'
                  << paint("  Training:  ", kYaleBlue)
                  << paint(steps == "0" ? epochs + " epoch(s)" : steps + " step(s)", kPaleSlate) << '\n'
                  << paint("  Context:   ", kYaleBlue) << paint(sequence + " tokens", kPaleSlate) << '\n'
                  << paint("  Save to:   ", kYaleBlue)
                  << paint(pathText(modelRuns), kPaleSlate) << '\n';
        if (confirm("Start this training run?", true)) {
            requireWindowsExportTools();
            break;
        }

        section("Review changes");
        std::cout << ' ' << paint("1)", kSeagrass) << ' '
                  << paint("Change dataset or training settings", kPaleSlate) << '\n'
                  << ' ' << paint("2)", kSeagrass) << ' '
                  << paint("Quit without starting", kPaleSlate) << '\n';
        while (true) {
            const std::string next = lower(readLine("? Choose 1 or 2 [2]: "));
            if (next.empty() || next == "2" || next == "q") return 0;
            if (next == "1" || next == "r") {
                datasetValue = pathText(dataset);
                break;
            }
            info("Enter 1 to change settings or 2 to quit.");
        }
    }

    settings["schema_version"] = "1";
    settings["bot_name"] = botName;
    settings["base_model"] = baseModel;
    settings["training_epochs"] = epochs;
    settings["training_steps"] = steps;
    settings["max_seq_length"] = sequence;
    settings["model_temperature"] = temperature;
    settings["system_prompt"] = systemPrompt;

    const fs::path selectedDataset = dataset;
    std::string runCode = formatRunCode();
    for (unsigned int attempt = 0; attempt < 65536 &&
         (fs::exists(modelRuns / runCode) || fs::exists(modelLogs / runCode)); ++attempt) {
        runCode = std::to_string((std::stoul(runCode) + 1) % 65536);
    }
    const fs::path runDir = modelRuns / runCode;
    const fs::path logDir = modelLogs / runCode;
    fs::create_directories(runDir);
    fs::create_directories(logDir);
    ensurePermissions(runDir, fs::perms::owner_all);
    ensurePermissions(logDir, fs::perms::owner_all);
    const fs::path datasetSnapshot = runDir / "dataset.jsonl";
    std::error_code snapshotError;
    if (!fs::copy_file(selectedDataset, datasetSnapshot, fs::copy_options::none, snapshotError)) {
        const std::string detail = snapshotError ? snapshotError.message() : "destination already exists";
        throw std::runtime_error("Could not snapshot dataset from " + pathText(selectedDataset) +
                                 " to " + pathText(datasetSnapshot) + ": " + detail);
    }
    ensurePermissions(datasetSnapshot, fs::perms::owner_read | fs::perms::owner_write);
    dataset = datasetSnapshot;
    settings["dataset_path"] = pathText(dataset);
    writeSettings(settingsPath, settings);
    info("Dataset snapshot saved to " + pathText(dataset));

    const fs::path eventPath = logDir / "events.jsonl";
    EventLog eventLog(eventPath, runCode);
    eventLog.write("initialization", "INFO", "Run started for " + botName);
    retainRecentLogs(modelLogs, logDir, 30);
    writeSettings(logDir / "settings.json", settings);
    ensurePermissions(logDir / "settings.json", fs::perms::owner_read | fs::perms::owner_write);

    std::map<std::string, std::string> environment{
        {"AARFORGE_BOT_NAME", botName},
        {"AARFORGE_RUN_CODE", runCode},
        {"AARFORGE_BASE_MODEL", baseModel},
        {"AARFORGE_DATASET", pathText(dataset)},
        {"AARFORGE_RUN_DIR", pathText(runDir)},
        {"AARFORGE_ADAPTER_DIR", pathText(runDir / "adapter")},
        {"AARFORGE_GGUF_DIR", pathText(runDir / "gguf")},
        {"AARFORGE_NUM_EPOCHS", epochs},
        {"AARFORGE_MAX_STEPS", steps},
        {"AARFORGE_MAX_SEQ_LENGTH", sequence},
        {"AARFORGE_MODEL_TEMP", temperature},
        {"AARFORGE_SYSTEM_PROMPT", systemPrompt},
    };
    if (accelerator == "amd") environment["HF_HUB_DISABLE_XET"] = "1";
    auto workerRun = [&](const std::string& stage) {
        eventLog.write(stage, "INFO", "Starting " + stage);
        const ProcessResult result = runProgram({pathText(python), pathText(worker), stage}, environment, &eventLog, stage);
        if (result.status != 0) {
            eventLog.write(stage, "ERROR", "Stage failed with exit code " + std::to_string(result.status));
            throw std::runtime_error(stage + " failed. Review " + pathText(eventPath));
        }
    };

    workerRun("preflight");
    workerRun("device");
    workerRun("validate");
    for (const auto& entry : sortedDirectories(modelRuns)) {
        if (entry != runDir && numericName(entry.filename().string())) fs::remove_all(entry);
    }
    section("Stage 1/2 | Fine-tuning");
    notice("Training metrics will be shown live; full logs are saved to " + pathText(eventPath));
    notice("Preparing the model and tokenizer can take several minutes. Progress will update in place below.");
    workerRun("train");
    section("Stage 2/2 | GGUF export");
    notice("Export progress will be shown live; full logs are saved to " + pathText(eventPath));
    workerRun("export");
    std::ifstream manifestStream(runDir / "gguf" / "export_manifest.json");
    std::ostringstream manifestContents;
    manifestContents << manifestStream.rdbuf();
    const bool hasProjector = std::regex_search(
        manifestContents.str(),
        std::regex(R"("mmproj_files"\s*:\s*\[\s*")"));
    std::string deployment;
    if (hasProjector && !confirm("A separate vision projector was exported. Attempt text-only Ollama deployment?", false)) {
        deployment = "Ollama deployment skipped for separate vision projector";
        warn("The main GGUF and vision projector remain in the run folder for compatible llama.cpp use.");
    } else {
        deployment = deployOllama(runDir, eventPath, runCode, botName);
    }
    eventLog.write("complete", "INFO", deployment);
    const fs::path report = logDir / "report.json";
    writeReport(report, {
        {"run_code", runCode}, {"model_name", botName}, {"status", deployment},
        {"run_directory", pathText(runDir)}, {"base_model", baseModel},
        {"dataset", pathText(dataset)}, {"dataset_source", pathText(selectedDataset)},
        {"event_log", pathText(eventPath)},
        {"adapter_directory", pathText(runDir / "adapter")},
        {"gguf_directory", pathText(runDir / "gguf")},
    });
    retainRecentLogs(modelLogs, logDir, 30);
    success("Run " + runCode + " completed.");
    std::cout << paint("Run artifacts: ", kYaleBlue) << paint(pathText(runDir), kPaleSlate) << '\n'
              << paint("Run log: ", kYaleBlue) << paint(pathText(eventPath), kPaleSlate) << '\n';
    return 0;
}

#ifndef _WIN32
std::string detectedRocmVersion() {
    std::ifstream stream("/opt/rocm/.info/version");
    std::string value;
    if (stream) std::getline(stream, value);
    if (!value.empty()) return trim(value);
    const auto amdSmi = findExecutable("amd-smi");
    if (amdSmi) {
        const auto result = captured({amdSmi->string(), "version"});
        std::smatch match;
        if (std::regex_search(result.output, match, std::regex(R"(ROCm version:\s*([0-9]+\.[0-9]+))")))
            return match[1].str();
    }
    return {};
}

std::string rocmWheelTag(const std::string& version) {
    std::smatch match;
    if (!std::regex_search(version, match, std::regex(R"(^([0-9]+)\.([0-9]+))"))) return {};
    const int major = std::stoi(match[1]);
    const int minor = std::stoi(match[2]);
    if (major == 6 && minor <= 4) return "rocm" + std::to_string(major) + "." + std::to_string(minor);
    if (major == 6) return "rocm6.4";
    if (major == 7 && minor <= 2) return "rocm" + std::to_string(major) + "." + std::to_string(minor);
    if (major >= 7) return "rocm7.2";
    return {};
}
#endif

void installUv() {
    if (findExecutable("uv")) return;
#ifdef _WIN32
    const auto curl = findExecutable("curl.exe");
    const auto powershell = findExecutable("powershell.exe");
    if (!curl || !powershell)
        throw std::runtime_error("curl.exe and Windows PowerShell are required to install Astral UV.");
    const fs::path destination = fs::temp_directory_path() /
        ("aarforge-uv-install-" + std::to_string(getpid()) + ".ps1");
    info("Installing Astral UV using its official PowerShell installer...");
    auto result = runProgram({pathText(*curl), "-fsSL", "https://astral.sh/uv/install.ps1",
                              "-o", pathText(destination)});
    if (result.status != 0) throw std::runtime_error("Could not download the UV installer.");
    result = runProgram({pathText(*powershell), "-NoProfile", "-ExecutionPolicy", "Bypass",
                         "-File", pathText(destination)});
    std::error_code removeError;
    fs::remove(destination, removeError);
    if (result.status != 0) throw std::runtime_error("UV installation failed.");
    std::vector<wchar_t> profile(32768);
    const DWORD profileLength = GetEnvironmentVariableW(L"USERPROFILE", profile.data(),
                                                         static_cast<DWORD>(profile.size()));
    if (profileLength == 0 || profileLength >= profile.size())
        throw std::runtime_error("USERPROFILE is not set.");
    prependPath(fs::path(std::wstring(profile.data(), profileLength)) / ".local" / "bin");
#else
    const char* home = std::getenv("HOME");
    const fs::path destination = fs::temp_directory_path() / ("aarforge-uv-install-" + std::to_string(getpid()) + ".sh");
    info("Installing Astral UV using its official installer...");
    auto result = runProgram({"curl", "-fsSL", "https://astral.sh/uv/install.sh", "-o", pathText(destination)});
    if (result.status != 0) throw std::runtime_error("Could not download the UV installer.");
    result = runProgram({"sh", pathText(destination)});
    fs::remove(destination);
    if (result.status != 0) throw std::runtime_error("UV installation failed.");
    prependPath(fs::path(std::string(home ? home : "")) / ".local" / "bin");
#endif
    if (!findExecutable("uv")) throw std::runtime_error("UV installed, but could not be found in PATH.");
}

void installOllamaIfRequested() {
    if (findExecutable("ollama")) return;
    if (!confirm("Ollama is not installed. Install it now? (training/export can run without it)", false)) return;
#ifdef _WIN32
    const auto winget = findExecutable("winget.exe");
    if (!winget) {
        warn("Windows Package Manager (winget) is unavailable. Install Ollama separately if you want to deploy models.");
        return;
    }
    const auto result = runProgram({pathText(*winget), "install", "--id", "Ollama.Ollama", "--exact",
                                    "--accept-package-agreements", "--accept-source-agreements"});
    if (result.status != 0) {
        warn("Ollama installation failed; AarForge can still train and export models.");
        return;
    }
    if (!findExecutable("ollama")) {
        std::vector<wchar_t> localAppData(32768);
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData.data(),
                                                      static_cast<DWORD>(localAppData.size()));
        if (length > 0 && length < localAppData.size()) {
            const fs::path ollamaDirectory =
                fs::path(std::wstring(localAppData.data(), length)) / "Programs" / "Ollama";
            if (fs::is_regular_file(ollamaDirectory / "ollama.exe")) prependPath(ollamaDirectory);
        }
    }
    if (!findExecutable("ollama"))
        warn("Ollama was installed, but could not be found in PATH. Restart AarForge to use it.");
#else
    const fs::path installer = fs::temp_directory_path() / ("aarforge-ollama-install-" + std::to_string(getpid()) + ".sh");
    auto result = runProgram({"curl", "-fsSL", "https://ollama.com/install.sh", "-o", pathText(installer)});
    if (result.status != 0) throw std::runtime_error("Could not download the Ollama installer.");
    result = runProgram({"sh", pathText(installer)});
    fs::remove(installer);
    if (result.status != 0) warn("Ollama installation failed; AarForge can still train and export models.");
#endif
}

#ifdef _WIN32
bool hasVisualStudioCppBuildTools() {
    const DWORD size = GetEnvironmentVariableW(L"ProgramFiles(x86)", nullptr, 0);
    if (size == 0) return false;
    std::vector<wchar_t> programFiles(size);
    const DWORD length = GetEnvironmentVariableW(L"ProgramFiles(x86)", programFiles.data(), size);
    if (length == 0 || length >= size) return false;
    const fs::path vswhere = fs::path(std::wstring(programFiles.data(), length)) /
                             "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
    if (!fs::is_regular_file(vswhere)) return false;
    const ProcessResult result = captured({
        pathText(vswhere), "-latest", "-products", "*", "-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"
    });
    return result.status == 0 && !trim(result.output).empty();
}

bool windowsToolRuns(const char* name) {
    const auto executable = findExecutable(name);
    if (!executable) return false;
    const ProcessResult result = captured({pathText(*executable), "--version"});
    return result.status == 0 && !trim(result.output).empty();
}

std::vector<std::string> missingWindowsExportTools() {
    std::vector<std::string> missing;
    for (const auto& [executable, label] : {
             std::pair{"git.exe", "Git"},
             std::pair{"cmake.exe", "CMake"},
             std::pair{"ninja.exe", "Ninja"}}) {
        if (!windowsToolRuns(executable)) missing.emplace_back(label);
    }
    if (!hasVisualStudioCppBuildTools()) missing.emplace_back("Visual Studio C++ Build Tools");
    return missing;
}
#endif

void requireWindowsExportTools() {
#ifdef _WIN32
    const auto missing = missingWindowsExportTools();
    if (missing.empty()) return;
    std::ostringstream message;
    message << "GGUF export cannot start because Windows build tools are missing:";
    for (const auto& tool : missing) message << ' ' << tool;
    message << ". Git Bash is not used; install Git for Windows with its command-line "
               "option enabled so git.exe is on PATH. Install CMake, Ninja, and Visual "
               "Studio 2022 Build Tools with the Desktop development with C++ workload, "
               "then reopen PowerShell. Unsloth's automatic winget installation failed "
               "during the previous export.";
    throw std::runtime_error(message.str());
#endif
}

void warnMissingExportTools() {
    std::vector<std::string> missing;
#ifdef _WIN32
    missing = missingWindowsExportTools();
#else
    for (const char* tool : {"git", "cmake", "make", "c++"}) {
        if (!findExecutable(tool)) missing.emplace_back(tool);
    }
#endif
    if (!missing.empty()) {
        std::ostringstream message;
        message << "Missing GGUF export build tools:";
        for (const auto& tool : missing) message << ' ' << tool;
#ifdef _WIN32
        message << ". Make Git for Windows' command-line executable available on PATH; "
                   "Git Bash is not required. Install CMake, Ninja, and Visual Studio 2022 "
                   "Build Tools with the Desktop development with C++ workload before training.";
#else
        message << ". Install them with your distribution package manager; GGUF export may fail.";
#endif
        warn(message.str());
    }
}

void setupEnvironment(const fs::path& workspace, const std::string& accelerator) {
    installUv();
    const auto uv = findExecutable("uv");
    if (!uv) throw std::runtime_error("UV executable is missing.");
    const fs::path venvDir = workspace / ".venv";
    const std::string pythonVersion =
#ifdef _WIN32
        "3.12";
    const fs::path venvPython = venvDir / "Scripts" / "python.exe";
#else
        "3.13";
    const fs::path venvPython = venvDir / "bin" / "python";
#endif
    auto result = runProgram({pathText(*uv), "python", "install", pythonVersion});
    if (result.status != 0) throw std::runtime_error("Could not install managed Python " + pythonVersion + ".");

    if (fs::exists(venvDir) && !fs::exists(venvPython)) {
        throw std::runtime_error("Existing .venv is incomplete (missing " + pathText(venvPython) +
                                 "). Rename or remove it, then rerun AarForge setup.");
    }
    if (fs::exists(venvPython)) {
        if (!executableFile(venvPython))
            throw std::runtime_error("Existing workspace Python is not an executable file: " + pathText(venvPython));
        const ProcessResult pythonVersionResult = captured({
            pathText(venvPython), "-c",
            "import sys; print(f'{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}')"
        });
        std::smatch versionMatch;
        if (pythonVersionResult.status != 0 ||
            !std::regex_search(pythonVersionResult.output, versionMatch, std::regex(R"(^([0-9]+)\.([0-9]+))"))) {
            throw std::runtime_error("Could not determine the Python version in the existing .venv.");
        }
        const int major = std::stoi(versionMatch[1].str());
        const int minor = std::stoi(versionMatch[2].str());
        const bool supportedPython =
#ifdef _WIN32
            major == 3 && minor == 12;
#else
            major == 3 && minor >= 10 && minor < 14;
#endif
        if (!supportedPython) {
#ifdef _WIN32
            warn("Existing .venv uses unsupported Python " + versionMatch[0].str() +
                 "; AarForge's Windows setup requires Python 3.12.");
#else
            warn("Existing .venv uses unsupported Python " + versionMatch[0].str() +
                 "; AarForge supports Python 3.10–3.13.");
#endif
            if (!confirm("Back up the existing environment and create a Python " + pythonVersion + " environment?", false))
                throw std::runtime_error("Setup cancelled; the existing virtual environment was preserved.");
            const std::string backupStem = ".venv.backup-" + std::to_string(std::time(nullptr)) +
                                           "-" + std::to_string(getpid());
            fs::path backup = workspace / backupStem;
            for (unsigned int suffix = 1; fs::exists(backup); ++suffix)
                backup = workspace / (backupStem + "-" + std::to_string(suffix));
            std::error_code renameError;
            fs::rename(venvDir, backup, renameError);
            if (renameError) throw std::runtime_error("Could not preserve the old environment at " +
                                                      pathText(backup) + ": " + renameError.message());
            info("Preserved the previous environment at " + pathText(backup));
        } else {
            info("Reusing existing Python " + versionMatch[0].str() + " environment.");
        }
    }
    if (!fs::exists(venvPython)) {
        result = runProgram({pathText(*uv), "venv", "--python", pythonVersion, pathText(venvDir)});
        if (result.status != 0) throw std::runtime_error("Could not create the AarForge Python environment.");
    }
    if (!executableFile(venvPython))
        throw std::runtime_error("Workspace Python environment is incomplete or its Python executable is not runnable: " +
                                 pathText(venvPython));
    const std::string python = pathText(venvPython);
    if (accelerator == "amd") {
#ifdef _WIN32
        const std::string rocm = "7.2.1";
        const std::string tag = "rocm7.2.1";
        warn("AMD ROCm on Windows is experimental and depends on a compatible Radeon driver.");
#else
        const std::string rocm = detectedRocmVersion();
        const std::string tag = rocmWheelTag(rocm);
#endif
        if (tag.empty()) throw std::runtime_error("ROCm version could not be detected. Install a supported ROCm version before using the AMD backend.");
        info("Installing ROCm PyTorch wheels for " + rocm + " (" + tag + "). AMD support is experimental.");
#ifdef _WIN32
        result = runProgram({pathText(*uv), "pip", "install", "--python", python,
                             "--index-url", "https://download.pytorch.org/whl/" + tag,
                             "--extra-index-url", "https://pypi.org/simple",
                             "--index-strategy", "unsafe-best-match",
                             "torch==2.9.1+rocm7.2.1",
                             "torchvision==0.24.1+rocm7.2.1",
                             "torchaudio==2.9.1+rocm7.2.1",
                             "--upgrade", "--force-reinstall"});
#else
        result = runProgram({pathText(*uv), "pip", "install", "--python", python,
                             "torch<2.15", "torchvision", "torchaudio", "--index-url",
                             "https://download.pytorch.org/whl/" + tag, "--upgrade", "--force-reinstall"});
#endif
        if (result.status != 0) throw std::runtime_error("Could not install ROCm PyTorch. Review AMD's supported ROCm/PyTorch matrix.");
        const auto freeze = runProgram({pathText(*uv), "pip", "freeze", "--python", python}, {}, nullptr, {}, false);
        if (freeze.status != 0) throw std::runtime_error("Could not pin ROCm PyTorch dependencies.");
        const fs::path overrides = workspace / ".venv" / "aarforge-torch-overrides.txt";
        std::ofstream pins(overrides);
        if (!pins) throw std::runtime_error("Could not create AMD PyTorch overrides: " + pathText(overrides));
        std::istringstream lines(freeze.output);
        std::string line;
        while (std::getline(lines, line)) {
            if (line.rfind("torch==", 0) == 0 || line.rfind("torchvision==", 0) == 0 ||
                line.rfind("torchaudio==", 0) == 0) pins << line << '\n';
        }
        pins << "triton ; sys_platform == 'never'\nxformers ; sys_platform == 'never'\n";
        pins.close();
        if (!pins) throw std::runtime_error("Could not write AMD PyTorch overrides: " + pathText(overrides));
        result = runProgram({pathText(*uv), "pip", "install", "--python", python,
                             "--overrides", pathText(overrides),
                             "unsloth[amd]==" + std::string(kUnslothVersion),
                             "transformers<=5.17.0", "trl<=1.15.0", "gguf",
                             "protobuf", "sentencepiece", "mistral_common"});
    } else {
#ifdef _WIN32
        result = runProgram({pathText(*uv), "pip", "install", "--python", python,
                             "--index-url", "https://pypi.org/simple",
                             "--extra-index-url", "https://download.pytorch.org/whl/cu128",
                             "--index-strategy", "unsafe-best-match", "--upgrade", "--reinstall",
                             "unsloth==" + std::string(kUnslothVersion),
                             "torch==2.9.1+cu128", "torchvision==0.24.1+cu128",
                             "torchaudio==2.9.1+cu128",
                             "transformers<=5.17.0", "trl<=1.15.0", "gguf",
                             "protobuf", "sentencepiece", "mistral_common"});
#else
        result = runProgram({pathText(*uv), "pip", "install", "--python", python,
                             "--upgrade", "--reinstall",
                             "unsloth==" + std::string(kUnslothVersion),
                             "torch<2.15", "transformers<=5.17.0", "trl<=1.15.0", "gguf",
                             "protobuf", "sentencepiece", "mistral_common"});
#endif
    }
    if (result.status != 0) throw std::runtime_error("AarForge Python dependency installation failed.");
    info("Checking Python dependency consistency...");
    result = runProgram({pathText(*uv), "pip", "check", "--python", python});
    if (result.status != 0) throw std::runtime_error("Python dependency consistency check failed.");
    std::map<std::string, std::string> environment;
    if (accelerator == "amd") environment["HF_HUB_DISABLE_XET"] = "1";
    result = runProgram({python, pathText(workspace / "AarForge" / "worker.py"), "preflight"}, environment);
    if (result.status != 0) throw std::runtime_error("Accelerator preflight failed. Review the dependency installation output.");
}

void installWorkspace(fs::path workspace, const fs::path& appRoot) {
    fs::create_directories(workspace);
    workspace = fs::canonical(workspace);
    const fs::path app = workspace / "AarForge";
    fs::create_directories(app / "Runs");
    fs::create_directories(app / "Logs");
    fs::create_directories(app / "Models");
#ifdef _WIN32
    const fs::path lockPath = app / ".install.lock";
    HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                          OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        throw std::runtime_error("Cannot acquire workspace lock " + pathText(lockPath) +
                             ": " + windowsError(error));
    }
#else
    const fs::path lockPath = app / ".install.lock";
    const int lock = open(lockPath.c_str(), O_CREAT | O_RDWR, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0)
        throw std::runtime_error("Another AarForge operation is using this workspace.");
#endif

    const fs::path packagedSplash = appRoot / "assets" / "ascii-logo.ans";
    if (!fs::is_regular_file(packagedSplash))
        throw std::runtime_error("Packaged splash image is missing: " + pathText(packagedSplash));
    fs::create_directories(app / "assets");
    fs::copy_file(packagedSplash, app / "assets" / "ascii-logo.ans",
                  fs::copy_options::overwrite_existing);

    const fs::path packagedWorker = appRoot / "python" / "worker.py";
    if (!fs::is_regular_file(packagedWorker)) throw std::runtime_error("Packaged Python ML backend is missing: " + pathText(packagedWorker));
    fs::copy_file(packagedWorker, app / "worker.py", fs::copy_options::overwrite_existing);
    ensurePermissions(app / "worker.py", fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec);
    const fs::path buildBinary = appRoot /
#ifdef _WIN32
        "build.exe";
#else
        "build";
#endif
    if (!fs::is_regular_file(buildBinary)) throw std::runtime_error("Packaged build command is missing: " + pathText(buildBinary));
    const fs::path workspaceBuild = workspace / "build";
    bool copyBuild = true;
    if (fs::exists(workspaceBuild)) {
        if (!fs::is_regular_file(workspaceBuild)) {
            throw std::runtime_error("Workspace build path is not a regular file: " + pathText(workspaceBuild));
        }
        std::error_code equivalentError;
        const bool sameFile = fs::equivalent(buildBinary, workspaceBuild, equivalentError);
        if (equivalentError) {
            throw std::runtime_error("Cannot compare workspace build file: " + equivalentError.message());
        }
        if (sameFile) {
            copyBuild = false;
        } else if (!aarforge::sameFileContents(buildBinary, workspaceBuild) &&
                   !confirm(pathText(workspaceBuild) + " differs from the latest build. Replace it?", false)) {
            throw std::runtime_error("Existing workspace build was not replaced; installation was not completed.");
        }
    }
    if (copyBuild) {
        fs::copy_file(buildBinary, workspaceBuild, fs::copy_options::overwrite_existing);
    }
    ensurePermissions(workspaceBuild, fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                                              fs::perms::group_read | fs::perms::group_exec |
                                              fs::perms::others_read | fs::perms::others_exec);

    const fs::path settings = app / "settings.json";
    if (!fs::exists(settings)) {
        const fs::path legacySettings = workspace / ".aarforge-settings.json";
        if (fs::is_regular_file(legacySettings)) {
            fs::copy_file(legacySettings, settings);
            ensurePermissions(settings, fs::perms::owner_read | fs::perms::owner_write);
            info("Migrated existing workspace settings to " + pathText(settings));
        } else {
            writeSettings(settings, {
                {"schema_version", "1"}, {"bot_name", "my_custom_bot"}, {"dataset_path", ""},
                {"base_model", kDefaultModel}, {"training_epochs", "3"}, {"training_steps", "60"},
                {"max_seq_length", "2048"}, {"model_temperature", "0.7"},
                {"system_prompt", kDefaultSystemPrompt},
            });
        }
    }
    const fs::path sampleDataset = workspace / "sample_dataset.jsonl";
    if (!fs::exists(sampleDataset)) {
        std::ofstream sample(sampleDataset);
        sample << R"({"messages":[{"role":"system","content":"You are an AI assistant trained with AarForge."},{"role":"user","content":"What dataset format does AarForge use?"},{"role":"assistant","content":"AarForge uses one JSON object per line with a messages array."}]})" << '\n';
    }
    std::string accelerator = "nvidia";
    const auto nvidia = findExecutable("nvidia-smi");
    const bool nvidiaDevice = nvidia &&
        captured({pathText(*nvidia), "--query-gpu=name", "--format=csv,noheader"}).status == 0;
    const bool amd = hasAmdDevice();
    section("Step 2 of 2 | GPU");
    if (nvidiaDevice && amd) {
        info("Choose which GPU backend AarForge should prepare.");
        const std::string choice = lower(promptValue("GPU backend: nvidia or amd (AMD support is not guaranteed)", "nvidia"));
        if (choice != "nvidia" && choice != "amd") throw std::runtime_error("Choose nvidia or amd.");
        accelerator = choice;
    } else if (!nvidiaDevice && amd) {
        accelerator = "amd";
        warn("AMD GPU detected. AarForge's ROCm path is experimental and may not work with every GPU/driver/model.");
    } else if (!nvidiaDevice) {
        warn("No NVIDIA or AMD GPU was detected. Setup can continue, but training requires a compatible accelerator.");
        info("Choose the backend you plan to use. You can finish setup without a GPU.");
        accelerator = lower(promptValue("Select backend to prepare (nvidia or amd)", "nvidia"));
        if (accelerator != "nvidia" && accelerator != "amd") throw std::runtime_error("Choose nvidia or amd.");
    }
    section("Installing dependencies");
    notice("This can take a while. AarForge will verify the Python environment before finishing.");
    setupEnvironment(workspace, accelerator);
    warnMissingExportTools();
    writeSettings(app / "runtime.json", {{"accelerator", accelerator}, {"version", AARFORGE_VERSION}});
    ensurePermissions(app / "runtime.json", fs::perms::owner_read | fs::perms::owner_write);
    installOllamaIfRequested();
    section("Workspace ready");
    success("AarForge is installed.");
    info("Workspace: " + pathText(workspace));
#ifdef _WIN32
    info("To start training: cd " + pathText(workspace) + " && .\\build.exe");
#else
    info("To start training: cd " + pathText(workspace) + " && ./build");
#endif
    info("Run files: " + pathText(app / "Runs"));
    info("Run logs: " + pathText(app / "Logs"));
#ifdef _WIN32
    CloseHandle(lock);
#else
    close(lock);
#endif
}

int installer(const fs::path& executable) {
    const fs::path appRoot = fs::canonical(executable).parent_path();
    section("Install | Choose workspace");
    const fs::path current = fs::current_path();
    notice("Pick the folder where you want to train and save models.");
    std::cout << ' ' << paint("1)", kSeagrass) << ' '
              << paint("Use this folder: ", kPaleSlate)
              << paint(pathText(current), kYaleBlue) << '\n'
              << ' ' << paint("2)", kSeagrass) << ' '
              << paint("Browse for another folder", kPaleSlate) << '\n';
    const std::string selection = readLine("? Choose 1 or 2, or enter a folder path [1]: ");
    fs::path workspace = current;
    if (selection == "2") workspace = chooseWorkspaceDirectory();
    else if (!selection.empty() && selection != "1") {
        workspace = pathFromText(expandHome(selection));
        if (workspace.empty()) throw std::runtime_error("Workspace path cannot be empty.");
    }
    installWorkspace(workspace, appRoot);
    return 0;
}

}  // namespace

int runMain(const std::vector<std::string>& arguments) {
    try {
        const int argc = static_cast<int>(arguments.size());
        bool noSplash = false;
        bool showHelp = false;
        bool showVersion = false;
        for (int index = 1; index < argc; ++index) {
            const std::string& argument = arguments[static_cast<std::size_t>(index)];
            if (argument == "--no-splash") noSplash = true;
            else if (argument == "--help" || argument == "-h") showHelp = true;
            else if (argument == "--version" || argument == "-V") showVersion = true;
            else if (argument == "--workspace") ++index;
        }

        const fs::path invocationPath = pathFromText(arguments[0]);
        std::string invokedAs = lower(pathText(invocationPath.filename()));
        if (invokedAs.ends_with(".exe")) invokedAs.resize(invokedAs.size() - 4);
        const auto locatedExecutable = invocationPath.has_parent_path()
            ? std::optional<fs::path>(invocationPath)
            : findExecutable(pathText(invocationPath));
        if (!locatedExecutable) throw std::runtime_error("Could not locate the AarForge executable.");
        const fs::path executable = fs::canonical(*locatedExecutable);
        if (!noSplash) showSplash(executable);

        if (showVersion) {
            std::cout << paint("AarForge", std::string(kColorBold) + kSeagrass)
                      << ' ' << paint(AARFORGE_VERSION, kPaleSlate) << '\n';
            return 0;
        }
        if (showHelp) {
            std::cout << paint("AarForge", std::string(kColorBold) + kSeagrass) << ' '
                      << paint(AARFORGE_VERSION, kPaleSlate) << "\n\n"
                      << "Usage:\n"
                      << "  aarforge-install                 Install AarForge into a workspace\n"
                      << "  aarforge-build [--workspace DIR] Train and export from a workspace\n"
                      << "\nRun aarforge-build inside the workspace or pass --workspace DIR.\n";
            return 0;
        }
        std::string executableName = lower(pathText(executable.filename()));
        if (executableName.ends_with(".exe")) executableName.resize(executableName.size() - 4);
        bool buildCommand = invokedAs == "build" || invokedAs == "aarforge-build" ||
                            executableName == "build";
        int firstOption = 1;
        if (!buildCommand && argc > 1 && arguments[1] == "build") {
            firstOption = 2;
            buildCommand = true;
        }
        if (!buildCommand) {
            for (int index = firstOption; index < argc; ++index) {
                if (arguments[static_cast<std::size_t>(index)] != "--no-splash") {
                    throw std::runtime_error("Unknown installer option: " +
                                             arguments[static_cast<std::size_t>(index)] +
                                             ". Use --help for usage.");
                }
            }
            return installer(executable);
        }

        fs::path workspace = fs::current_path();
        for (int index = firstOption; index < argc; ++index) {
            const std::string& argument = arguments[static_cast<std::size_t>(index)];
            if (argument == "--no-splash") {
                continue;
            } else if (argument == "--workspace") {
                if (index + 1 >= argc) throw std::runtime_error("--workspace requires a directory path.");
                workspace = pathFromText(expandHome(arguments[static_cast<std::size_t>(++index)]));
            } else {
                throw std::runtime_error("Unknown build option: " + argument + ". Use --help for usage.");
            }
        }

        if (workspace.is_relative()) workspace = fs::current_path() / workspace;
        return build(workspace.lexically_normal());
    } catch (const std::exception& error) {
        std::cerr << '\n'
                  << paint("[ERROR]", std::string(kColorBold) + kPaleSlate + kCarbonBlackBackground,
                           STDERR_FILENO)
                  << ' ' << paint(error.what(), kPaleSlate, STDERR_FILENO) << '\n';
        return 1;
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    for (const DWORD descriptor : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        HANDLE console = GetStdHandle(descriptor);
        DWORD mode = 0;
        if (console != INVALID_HANDLE_VALUE && GetConsoleMode(console, &mode))
            SetConsoleMode(console, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(argc));
    for (int index = 0; index < argc; ++index) arguments.push_back(narrow(argv[index]));
    return runMain(arguments);
}
#else
int main(int argc, char** argv) {
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(argc));
    for (int index = 0; index < argc; ++index) arguments.emplace_back(argv[index]);
    return runMain(arguments);
}
#endif

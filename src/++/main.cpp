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
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <poll.h>
#include <regex>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using aarforge::SelectorAction;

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

bool colorEnabled(int fileDescriptor) {
    const char* terminal = std::getenv("TERM");
    return std::getenv("NO_COLOR") == nullptr && isatty(fileDescriptor) &&
           terminal && *terminal && std::string(terminal) != "dumb";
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
        if (!splash) throw std::runtime_error("Cannot read splash image: " + candidate.string());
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
    if (value == "~" || value.rfind("~/", 0) == 0) {
        const char* home = std::getenv("HOME");
        if (home) return std::string(home) + value.substr(1);
    }
    return value;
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
    std::error_code error;
    fs::permissions(path, permissions, fs::perm_options::replace, error);
    if (error) throw std::runtime_error("Cannot set permissions on " + path.string() + ": " + error.message());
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
        return left.filename().string() < right.filename().string();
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
    gmtime_r(&time, &utc);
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
        if (!stream) throw std::runtime_error("Cannot write event log: " + path_.string());
        stream << "{\"timestamp\":\"" << aarforge::jsonEscape(timestampUtc())
               << "\",\"run_code\":\"" << aarforge::jsonEscape(runCode_)
               << "\",\"stage\":\"" << aarforge::jsonEscape(stage)
               << "\",\"severity\":\"" << aarforge::jsonEscape(severity)
               << "\",\"message\":\"" << aarforge::jsonEscape(message) << "\"}\n";
        if (!stream) throw std::runtime_error("Failed writing event log: " + path_.string());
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
            if (std::regex_search(line, errorPattern)) severity = "ERROR";
            else if (std::regex_search(line, warningPattern)) severity = "WARN";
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
        pending.append(buffer.data(), static_cast<std::size_t>(count));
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
    return result;
}

std::optional<fs::path> findExecutable(const std::string& name) {
    const char* pathValue = std::getenv("PATH");
    if (!pathValue) return std::nullopt;
    std::stringstream paths(pathValue);
    std::string part;
    while (std::getline(paths, part, ':')) {
        const fs::path candidate = fs::path(part.empty() ? "." : part) / name;
        if (access(candidate.c_str(), X_OK) == 0) return fs::absolute(candidate);
    }
    return std::nullopt;
}

ProcessResult captured(const std::vector<std::string>& args) {
    return runProgram(args, {}, nullptr, {}, false);
}

std::map<std::string, std::string> loadSettings(const fs::path& path) {
    if (!fs::exists(path)) return {};
    std::ifstream stream(path);
    if (!stream) throw std::runtime_error("Cannot read settings: " + path.string());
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
    const fs::path temporary = path.string() + ".tmp";
    {
        std::ofstream stream(temporary, std::ios::trunc);
        if (!stream) throw std::runtime_error("Cannot write settings: " + temporary.string());
        stream << "{\n";
        std::size_t index = 0;
        for (const auto& [key, value] : values) {
            stream << "  \"" << aarforge::jsonEscape(key) << "\": \""
                   << aarforge::jsonEscape(value) << "\"";
            if (++index != values.size()) stream << ',';
            stream << '\n';
        }
        stream << "}\n";
        if (!stream) throw std::runtime_error("Failed writing settings: " + temporary.string());
    }
    fs::rename(temporary, path);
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
        std::cout << paint("Current folder: ", kYaleBlue) << paint(current.string(), kPaleSlate) << '\n'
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
                      << ' ' << paint(directories[index].filename().string() + "/", kPaleSlate) << '\n';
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
                current /= name;
                fs::create_directories(current);
                display.finish();
                return fs::canonical(current);
            }
            if (input.size() == 1 && (input == "m" || input == "M")) {
                const auto path = expandHome(readLine("? Workspace path: "));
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
        std::cout << paint("Current folder: ", kYaleBlue) << paint(current.string(), kPaleSlate) << '\n'
                  << ' ' << paint("0)", kSeagrass) << ' '
                  << paint("Enter a dataset path manually", kPaleSlate) << '\n'
                  << ' ' << paint("u)", kSeagrass) << ' ' << paint("Go to parent directory", kPaleSlate) << '\n';
        const auto directories = sortedDirectories(current);
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(current)) {
            std::error_code error;
            if (!entry.is_regular_file(error)) continue;
            auto extension = lower(entry.path().extension().string());
            if (extension == ".jsonl" && access(entry.path().c_str(), R_OK) == 0) files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (std::size_t index = 0; index < directories.size(); ++index)
            std::cout << ' ' << paint(std::to_string(index + 1) + ")", kSeagrass)
                      << ' ' << paint("[folder] " + directories[index].filename().string() + "/", kPaleSlate) << '\n';
        for (std::size_t index = 0; index < files.size(); ++index)
            std::cout << ' ' << paint(std::to_string(directories.size() + index + 1) + ")", kSeagrass)
                      << ' ' << paint("[dataset] " + files[index].filename().string(), kPaleSlate) << '\n';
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
            const fs::path path = expandHome(readLine("? Dataset path: "));
            if (!fs::is_regular_file(path) || lower(path.extension().string()) != ".jsonl" ||
                access(path.c_str(), R_OK) != 0) {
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
    if (!stream) throw std::runtime_error("Cannot write run report: " + path.string());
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
    return captured({ollama.string(), "show", model}).status == 0;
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
    auto result = runProgram({ollama.string(), "create", staging, "-f", (runDir / "Modelfile").string()},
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
        result = runProgram({ollama.string(), "cp", botName, backup}, {}, &log, "ollama-backup");
        if (result.status != 0 || !ollamaHas(ollama, backup))
            throw std::runtime_error("Could not verify an Ollama backup; existing model was left untouched.");
        oldModelBackedUp = true;
        result = runProgram({ollama.string(), "rm", botName}, {}, &log, "ollama-remove");
        if (result.status != 0) throw std::runtime_error("Could not safely remove the previous Ollama model.");
    }
    result = runProgram({ollama.string(), "cp", staging, botName}, {}, &log, "ollama-promote");
    if (result.status != 0 || !ollamaHas(ollama, botName)) {
        if (oldModelBackedUp) {
            runProgram({ollama.string(), "cp", backup, botName}, {}, &log, "ollama-restore");
            warn("Promotion failed; a previous model backup remains as '" + backup + "'.");
        }
        throw std::runtime_error("Could not verify final Ollama model promotion.");
    }
    if (oldModelBackedUp) runProgram({ollama.string(), "rm", backup}, {}, &log, "ollama-remove-backup");
    runProgram({ollama.string(), "rm", staging}, {}, &log, "ollama-cleanup");
    success("Ollama model deployed: ollama run " + botName);
    return "Ollama deployment successful";
}

int build(const fs::path& workspace) {
    const fs::path appDir = workspace / "AarForge";
    const fs::path settingsPath = appDir / "settings.json";
    const fs::path worker = appDir / "worker.py";
    const fs::path python = workspace / ".venv" / "bin" / "python";
    section("Build | Workspace check");
    info("Workspace: " + workspace.string());
    if (!fs::is_regular_file(worker) || !fs::is_regular_file(python)) {
        throw std::runtime_error("AarForge is not installed in this workspace. Run aarforge-install here, then try again.");
    }
    const auto nvidia = findExecutable("nvidia-smi");
    const bool amdDevice = fs::exists("/dev/kfd");
    const auto nvidiaProbe = nvidia ?
        captured({nvidia->string(), "--query-gpu=name", "--format=csv,noheader"}) : ProcessResult{};
    const bool nvidiaDevice = nvidiaProbe.status == 0 && !trim(nvidiaProbe.output).empty();
    if (!nvidiaDevice && !amdDevice) {
        throw std::runtime_error("No NVIDIA or AMD compute device detected. NVIDIA is fully supported; AMD requires a compatible ROCm setup.");
    }
    const auto runtime = loadSettings(appDir / "runtime.json");
    const std::string accelerator = setting(runtime, "accelerator", nvidiaDevice ? "nvidia" : "amd");
    if (accelerator == "amd") {
        info("AMD GPU device node detected; verifying ROCm through PyTorch.");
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
        if (!datasetValue.empty() && fs::is_regular_file(datasetValue) &&
            lower(fs::path(datasetValue).extension().string()) == ".jsonl" &&
            confirm("Reuse the previous dataset (" + datasetValue + ")?", true)) {
            dataset = fs::canonical(datasetValue);
        } else {
            dataset = chooseDataset();
        }
        section("Step 3 of 5 | Base model");
        info("Use a Hugging Face model ID such as org/model, or a local model folder.");
        baseModel = expandHome(promptValue("Hugging Face model ID or local model directory", baseModel));
        if (baseModel.empty() || (baseModel.find('/') == std::string::npos && !fs::is_directory(baseModel)))
            throw std::runtime_error("Base model must be a Hugging Face org/model ID or existing local directory.");
        if (fs::is_directory(baseModel)) baseModel = fs::canonical(baseModel).string();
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
                  << paint("  Dataset:   ", kYaleBlue) << paint(dataset.string(), kPaleSlate) << '\n'
                  << paint("  Training:  ", kYaleBlue)
                  << paint(steps == "0" ? epochs + " epoch(s)" : steps + " step(s)", kPaleSlate) << '\n'
                  << paint("  Context:   ", kYaleBlue) << paint(sequence + " tokens", kPaleSlate) << '\n'
                  << paint("  Save to:   ", kYaleBlue)
                  << paint((appDir / "Runs" / botName).string(), kPaleSlate) << '\n';
        if (confirm("Start this training run?", true)) break;

        section("Review changes");
        std::cout << ' ' << paint("1)", kSeagrass) << ' '
                  << paint("Change dataset or training settings", kPaleSlate) << '\n'
                  << ' ' << paint("2)", kSeagrass) << ' '
                  << paint("Quit without starting", kPaleSlate) << '\n';
        while (true) {
            const std::string next = lower(readLine("? Choose 1 or 2 [2]: "));
            if (next.empty() || next == "2" || next == "q") return 0;
            if (next == "1" || next == "r") {
                datasetValue = dataset.string();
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
        throw std::runtime_error("Could not snapshot dataset from " + selectedDataset.string() +
                                 " to " + datasetSnapshot.string() + ": " + detail);
    }
    ensurePermissions(datasetSnapshot, fs::perms::owner_read | fs::perms::owner_write);
    dataset = datasetSnapshot;
    settings["dataset_path"] = dataset.string();
    writeSettings(settingsPath, settings);
    info("Dataset snapshot saved to " + dataset.string());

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
        {"AARFORGE_DATASET", dataset.string()},
        {"AARFORGE_RUN_DIR", runDir.string()},
        {"AARFORGE_ADAPTER_DIR", (runDir / "adapter").string()},
        {"AARFORGE_GGUF_DIR", (runDir / "gguf").string()},
        {"AARFORGE_NUM_EPOCHS", epochs},
        {"AARFORGE_MAX_STEPS", steps},
        {"AARFORGE_MAX_SEQ_LENGTH", sequence},
        {"AARFORGE_MODEL_TEMP", temperature},
        {"AARFORGE_SYSTEM_PROMPT", systemPrompt},
    };
    if (accelerator == "amd") environment["HF_HUB_DISABLE_XET"] = "1";
    auto workerRun = [&](const std::string& stage) {
        eventLog.write(stage, "INFO", "Starting " + stage);
        const ProcessResult result = runProgram({python.string(), worker.string(), stage}, environment, &eventLog, stage);
        if (result.status != 0) {
            eventLog.write(stage, "ERROR", "Stage failed with exit code " + std::to_string(result.status));
            throw std::runtime_error(stage + " failed. Review " + eventPath.string());
        }
    };

    workerRun("preflight");
    workerRun("device");
    workerRun("validate");
    for (const auto& entry : sortedDirectories(modelRuns)) {
        if (entry != runDir && numericName(entry.filename().string())) fs::remove_all(entry);
    }
    section("Stage 1/2 | Fine-tuning");
    notice("Training metrics will be shown live; full logs are saved to " + eventPath.string());
    notice("Preparing the model and tokenizer can take several minutes. Progress will update in place below.");
    workerRun("train");
    section("Stage 2/2 | GGUF export");
    notice("Export progress will be shown live; full logs are saved to " + eventPath.string());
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
        {"run_directory", runDir.string()}, {"base_model", baseModel},
        {"dataset", dataset.string()}, {"dataset_source", selectedDataset.string()},
        {"event_log", eventPath.string()},
        {"adapter_directory", (runDir / "adapter").string()},
        {"gguf_directory", (runDir / "gguf").string()},
    });
    retainRecentLogs(modelLogs, logDir, 30);
    success("Run " + runCode + " completed.");
    std::cout << paint("Run artifacts: ", kYaleBlue) << paint(runDir.string(), kPaleSlate) << '\n'
              << paint("Run log: ", kYaleBlue) << paint(eventPath.string(), kPaleSlate) << '\n';
    return 0;
}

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

void installUv() {
    if (findExecutable("uv")) return;
    const char* home = std::getenv("HOME");
    const fs::path destination = fs::temp_directory_path() / ("aarforge-uv-install-" + std::to_string(getpid()) + ".sh");
    info("Installing Astral UV using its official installer...");
    auto result = runProgram({"curl", "-fsSL", "https://astral.sh/uv/install.sh", "-o", destination.string()});
    if (result.status != 0) throw std::runtime_error("Could not download the UV installer.");
    result = runProgram({"sh", destination.string()});
    fs::remove(destination);
    if (result.status != 0) throw std::runtime_error("UV installation failed.");
    const std::string path = std::string(home ? home : "") + "/.local/bin";
    const char* oldPath = std::getenv("PATH");
    setenv("PATH", (path + ":" + (oldPath ? oldPath : "")).c_str(), 1);
    if (!findExecutable("uv")) throw std::runtime_error("UV installed, but could not be found in PATH.");
}

void installOllamaIfRequested() {
    if (findExecutable("ollama")) return;
    if (!confirm("Ollama is not installed. Install it now? (training/export can run without it)", false)) return;
    const fs::path installer = fs::temp_directory_path() / ("aarforge-ollama-install-" + std::to_string(getpid()) + ".sh");
    auto result = runProgram({"curl", "-fsSL", "https://ollama.com/install.sh", "-o", installer.string()});
    if (result.status != 0) throw std::runtime_error("Could not download the Ollama installer.");
    result = runProgram({"sh", installer.string()});
    fs::remove(installer);
    if (result.status != 0) warn("Ollama installation failed; AarForge can still train and export models.");
}

void warnMissingExportTools() {
    std::vector<std::string> missing;
    for (const char* tool : {"git", "cmake", "make", "c++"}) {
        if (!findExecutable(tool)) missing.emplace_back(tool);
    }
    if (!missing.empty()) {
        std::ostringstream message;
        message << "Missing GGUF export build tools:";
        for (const auto& tool : missing) message << ' ' << tool;
        message << ". Install them with your distribution package manager; GGUF export may fail.";
        warn(message.str());
    }
}

void setupEnvironment(const fs::path& workspace, const std::string& accelerator) {
    installUv();
    const auto uv = findExecutable("uv");
    if (!uv) throw std::runtime_error("UV executable is missing.");
    const fs::path venvDir = workspace / ".venv";
    const fs::path venvPython = venvDir / "bin" / "python";
    auto result = runProgram({uv->string(), "python", "install", "3.13"});
    if (result.status != 0) throw std::runtime_error("Could not install managed Python 3.13.");

    if (fs::exists(venvDir) && !fs::exists(venvPython)) {
        throw std::runtime_error("Existing .venv is incomplete (missing .venv/bin/python). Rename or remove it, then rerun AarForge setup.");
    }
    if (fs::exists(venvPython)) {
        if (!fs::is_regular_file(venvPython) || access(venvPython.c_str(), X_OK) != 0)
            throw std::runtime_error("Existing .venv/bin/python is not an executable file.");
        const ProcessResult pythonVersion = captured({
            venvPython.string(), "-c",
            "import sys; print(f'{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}')"
        });
        std::smatch versionMatch;
        if (pythonVersion.status != 0 ||
            !std::regex_search(pythonVersion.output, versionMatch, std::regex(R"(^([0-9]+)\.([0-9]+))"))) {
            throw std::runtime_error("Could not determine the Python version in the existing .venv.");
        }
        const int major = std::stoi(versionMatch[1].str());
        const int minor = std::stoi(versionMatch[2].str());
        if (major != 3 || minor < 10 || minor >= 14) {
            warn("Existing .venv uses unsupported Python " + versionMatch[0].str() + "; AarForge supports Python 3.10–3.13.");
            if (!confirm("Back up the existing environment and create a Python 3.13 environment?", false))
                throw std::runtime_error("Setup cancelled; the existing virtual environment was preserved.");
            const std::string backupStem = ".venv.backup-" + std::to_string(std::time(nullptr)) +
                                           "-" + std::to_string(getpid());
            fs::path backup = workspace / backupStem;
            for (unsigned int suffix = 1; fs::exists(backup); ++suffix)
                backup = workspace / (backupStem + "-" + std::to_string(suffix));
            std::error_code renameError;
            fs::rename(venvDir, backup, renameError);
            if (renameError) throw std::runtime_error("Could not preserve the old environment at " +
                                                      backup.string() + ": " + renameError.message());
            info("Preserved the previous environment at " + backup.string());
        } else {
            info("Reusing existing Python " + versionMatch[0].str() + " environment.");
        }
    }
    if (!fs::exists(venvPython)) {
        result = runProgram({uv->string(), "venv", "--python", "3.13", (workspace / ".venv").string()});
        if (result.status != 0) throw std::runtime_error("Could not create the AarForge Python environment.");
    }
    if (!fs::is_regular_file(venvPython) || access(venvPython.c_str(), X_OK) != 0)
        throw std::runtime_error("Workspace Python environment is incomplete or its Python executable is not runnable.");
    const std::string python = venvPython.string();
    if (accelerator == "amd") {
        const std::string rocm = detectedRocmVersion();
        const std::string tag = rocmWheelTag(rocm);
        if (tag.empty()) throw std::runtime_error("ROCm version could not be detected. Install a supported ROCm version before using the AMD backend.");
        info("Installing ROCm PyTorch wheels for " + rocm + " (" + tag + "). AMD support is experimental.");
        result = runProgram({uv->string(), "pip", "install", "--python", python,
                             "torch<2.15", "torchvision", "torchaudio", "--index-url",
                             "https://download.pytorch.org/whl/" + tag, "--upgrade", "--force-reinstall"});
        if (result.status != 0) throw std::runtime_error("Could not install ROCm PyTorch. Review AMD's supported ROCm/PyTorch matrix.");
        const auto freeze = runProgram({uv->string(), "pip", "freeze", "--python", python}, {}, nullptr, {}, false);
        if (freeze.status != 0) throw std::runtime_error("Could not pin ROCm PyTorch dependencies.");
        const fs::path overrides = workspace / ".venv" / "aarforge-torch-overrides.txt";
        std::ofstream pins(overrides);
        if (!pins) throw std::runtime_error("Could not create AMD PyTorch overrides: " + overrides.string());
        std::istringstream lines(freeze.output);
        std::string line;
        while (std::getline(lines, line)) {
            if (line.rfind("torch==", 0) == 0 || line.rfind("torchvision==", 0) == 0 ||
                line.rfind("torchaudio==", 0) == 0) pins << line << '\n';
        }
        pins << "triton ; sys_platform == 'never'\nxformers ; sys_platform == 'never'\n";
        pins.close();
        if (!pins) throw std::runtime_error("Could not write AMD PyTorch overrides: " + overrides.string());
        result = runProgram({uv->string(), "pip", "install", "--python", python,
                             "--overrides", overrides.string(),
                             "unsloth[amd]==" + std::string(kUnslothVersion),
                             "transformers<=5.17.0", "trl<=1.15.0", "gguf"});
    } else {
        result = runProgram({uv->string(), "pip", "install", "--python", python,
                             "--upgrade", "--reinstall",
                             "unsloth==" + std::string(kUnslothVersion),
                             "torch<2.15", "transformers<=5.17.0", "trl<=1.15.0", "gguf"});
    }
    if (result.status != 0) throw std::runtime_error("AarForge Python dependency installation failed.");
    info("Checking Python dependency consistency...");
    result = runProgram({uv->string(), "pip", "check", "--python", python});
    if (result.status != 0) throw std::runtime_error("Python dependency consistency check failed.");
    std::map<std::string, std::string> environment;
    if (accelerator == "amd") environment["HF_HUB_DISABLE_XET"] = "1";
    result = runProgram({python, (workspace / "AarForge" / "worker.py").string(), "preflight"}, environment);
    if (result.status != 0) throw std::runtime_error("Accelerator preflight failed. Review the dependency installation output.");
}

void installWorkspace(fs::path workspace, const fs::path& appRoot) {
    fs::create_directories(workspace);
    workspace = fs::canonical(workspace);
    const fs::path app = workspace / "AarForge";
    fs::create_directories(app / "Runs");
    fs::create_directories(app / "Logs");
    fs::create_directories(app / "Models");
    const fs::path lockPath = app / ".install.lock";
    const int lock = open(lockPath.c_str(), O_CREAT | O_RDWR, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0)
        throw std::runtime_error("Another AarForge operation is using this workspace.");

    const fs::path packagedSplash = appRoot / "assets" / "ascii-logo.ans";
    if (!fs::is_regular_file(packagedSplash))
        throw std::runtime_error("Packaged splash image is missing: " + packagedSplash.string());
    fs::create_directories(app / "assets");
    fs::copy_file(packagedSplash, app / "assets" / "ascii-logo.ans",
                  fs::copy_options::overwrite_existing);

    const fs::path packagedWorker = appRoot / "python" / "worker.py";
    if (!fs::is_regular_file(packagedWorker)) throw std::runtime_error("Packaged Python ML backend is missing: " + packagedWorker.string());
    fs::copy_file(packagedWorker, app / "worker.py", fs::copy_options::overwrite_existing);
    ensurePermissions(app / "worker.py", fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec);
    const fs::path buildBinary = appRoot / "build";
    if (!fs::is_regular_file(buildBinary)) throw std::runtime_error("Packaged build command is missing: " + buildBinary.string());
    const fs::path workspaceBuild = workspace / "build";
    bool copyBuild = true;
    if (fs::exists(workspaceBuild)) {
        if (!fs::is_regular_file(workspaceBuild)) {
            throw std::runtime_error("Workspace build path is not a regular file: " + workspaceBuild.string());
        }
        std::error_code equivalentError;
        const bool sameFile = fs::equivalent(buildBinary, workspaceBuild, equivalentError);
        if (equivalentError) {
            throw std::runtime_error("Cannot compare workspace build file: " + equivalentError.message());
        }
        if (sameFile) {
            copyBuild = false;
        } else if (!aarforge::sameFileContents(buildBinary, workspaceBuild) &&
                   !confirm(workspaceBuild.string() + " differs from the latest build. Replace it?", false)) {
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
            info("Migrated existing workspace settings to " + settings.string());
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
        captured({nvidia->string(), "--query-gpu=name", "--format=csv,noheader"}).status == 0;
    const bool amd = fs::exists("/dev/kfd");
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
        warn("No NVIDIA GPU or AMD ROCm device node detected. Setup can continue, but training requires a compatible accelerator.");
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
    info("Workspace: " + workspace.string());
    info("To start training: cd " + workspace.string() + " && ./build");
    info("Run files: " + (app / "Runs").string());
    info("Run logs: " + (app / "Logs").string());
    close(lock);
}

int installer(const fs::path& executable) {
    const fs::path appRoot = fs::canonical(executable).parent_path();
    section("Install | Choose workspace");
    const fs::path current = fs::current_path();
    notice("Pick the folder where you want to train and save models.");
    std::cout << ' ' << paint("1)", kSeagrass) << ' '
              << paint("Use this folder: ", kPaleSlate)
              << paint(current.string(), kYaleBlue) << '\n'
              << ' ' << paint("2)", kSeagrass) << ' '
              << paint("Browse for another folder", kPaleSlate) << '\n';
    const std::string selection = readLine("? Choose 1 or 2, or enter a folder path [1]: ");
    fs::path workspace = current;
    if (selection == "2") workspace = chooseWorkspaceDirectory();
    else if (!selection.empty() && selection != "1") {
        workspace = expandHome(selection);
        if (workspace.empty()) throw std::runtime_error("Workspace path cannot be empty.");
    }
    installWorkspace(workspace, appRoot);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        bool noSplash = false;
        bool showHelp = false;
        bool showVersion = false;
        for (int index = 1; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "--no-splash") noSplash = true;
            else if (argument == "--help" || argument == "-h") showHelp = true;
            else if (argument == "--version" || argument == "-V") showVersion = true;
            else if (argument == "--workspace") ++index;
        }

        const fs::path invocationPath(argv[0]);
        const std::string invokedAs = invocationPath.filename().string();
        const auto locatedExecutable = invocationPath.has_parent_path()
            ? std::optional<fs::path>(invocationPath)
            : findExecutable(invocationPath.string());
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
        bool buildCommand = invokedAs == "build" || invokedAs == "aarforge-build" ||
                            executable.filename() == "build";
        int firstOption = 1;
        if (!buildCommand && argc > 1 && std::string(argv[1]) == "build") {
            firstOption = 2;
            buildCommand = true;
        }
        if (!buildCommand) {
            for (int index = firstOption; index < argc; ++index) {
                if (std::string(argv[index]) != "--no-splash") {
                    throw std::runtime_error("Unknown installer option: " + std::string(argv[index]) +
                                             ". Use --help for usage.");
                }
            }
            return installer(executable);
        }

        fs::path workspace = fs::current_path();
        for (int index = firstOption; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "--no-splash") {
                continue;
            } else if (argument == "--workspace") {
                if (index + 1 >= argc) throw std::runtime_error("--workspace requires a directory path.");
                workspace = expandHome(argv[++index]);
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

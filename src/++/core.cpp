#include "core.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <regex>
#include <stdexcept>

namespace aarforge {
namespace {

void skipWhitespace(const std::string& input, std::size_t& offset) {
    while (offset < input.size() &&
           std::isspace(static_cast<unsigned char>(input[offset]))) {
        ++offset;
    }
}

std::string parseString(const std::string& input, std::size_t& offset) {
    if (offset >= input.size() || input[offset] != '"') {
        throw std::runtime_error("Expected a JSON string.");
    }
    ++offset;
    std::string value;
    while (offset < input.size()) {
        const char current = input[offset++];
        if (current == '"') {
            return value;
        }
        if (current != '\\') {
            value.push_back(current);
            continue;
        }
        if (offset >= input.size()) {
            throw std::runtime_error("Incomplete JSON escape.");
        }
        const char escaped = input[offset++];
        switch (escaped) {
            case '"': value.push_back('"'); break;
            case '\\': value.push_back('\\'); break;
            case '/': value.push_back('/'); break;
            case 'b': value.push_back('\b'); break;
            case 'f': value.push_back('\f'); break;
            case 'n': value.push_back('\n'); break;
            case 'r': value.push_back('\r'); break;
            case 't': value.push_back('\t'); break;
            case 'u': {
                if (offset + 4 > input.size()) {
                    throw std::runtime_error("Incomplete Unicode escape in settings.");
                }
                unsigned int codepoint = 0;
                for (int i = 0; i < 4; ++i) {
                    const char digit = input[offset++];7
                    codepoint <<= 4;
                    if (digit >= '0' && digit <= '9') codepoint += digit - '0';
                    else if (digit >= 'a' && digit <= 'f') codepoint += digit - 'a' + 10;
                    else if (digit >= 'A' && digit <= 'F') codepoint += digit - 'A' + 10;
                    else throw std::runtime_error("Invalid Unicode escape in settings.");
                }
                if (codepoint <= 0x7f) {
                    value.push_back(static_cast<char>(codepoint));
                } else if (codepoint <= 0x7ff) {
                    value.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
                    value.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
                } else {
                    value.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
                    value.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
                    value.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
                }
                break;
            }
            default: throw std::runtime_error("Invalid JSON escape in settings.");
        }
    }
    throw std::runtime_error("Unterminated JSON string in settings.");
}

void skipValue(const std::string& input, std::size_t& offset) {
    skipWhitespace(input, offset);
    if (offset >= input.size()) {
        throw std::runtime_error("Missing JSON value in settings.");
    }
    if (input[offset] == '"') {
        static_cast<void>(parseString(input, offset));
        return;
    }
    const char opening = input[offset];
    if (opening == '{' || opening == '[') {
        const char closing = opening == '{' ? '}' : ']';
        int depth = 0;
        bool quoted = false;
        bool escaped = false;
        while (offset < input.size()) {
            const char current = input[offset++];
            if (quoted) {
                if (escaped) escaped = false;
                else if (current == '\\') escaped = true;
                else if (current == '"') quoted = false;
                continue;
            }
            if (current == '"') quoted = true;
            else if (current == opening) ++depth;
            else if (current == closing && --depth == 0) return;
        }
        throw std::runtime_error("Unterminated nested JSON value in settings.");
    }
    while (offset < input.size() && input[offset] != ',' &&
           input[offset] != '}' && input[offset] != ']') {
        ++offset;
    }
}

}  // namespace

std::string jsonEscape(const std::string& value) {
    std::string result;
    result.reserve(value.size() + 2);
    for (const unsigned char character : value) {
        switch (character) {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\b': result += "\\b"; break;
            case '\f': result += "\\f"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:
                if (character < 0x20) {
                    constexpr char hex[] = "0123456789abcdef";
                    result += "\\u00";
                    result.push_back(hex[(character >> 4) & 0x0f]);
                    result.push_back(hex[character & 0x0f]);
                } else {
                    result.push_back(static_cast<char>(character));
                }
        }
    }
    return result;
}

bool sameFileContents(const std::filesystem::path& leftPath,
                      const std::filesystem::path& rightPath) {
    std::ifstream left(leftPath, std::ios::binary);
    if (!left) {
        throw std::runtime_error("Cannot read file for comparison: " + leftPath.string());
    }
    std::ifstream right(rightPath, std::ios::binary);
    if (!right) {
        throw std::runtime_error("Cannot read file for comparison: " + rightPath.string());
    }

    std::array<char, 8192> leftBuffer{};
    std::array<char, 8192> rightBuffer{};
    for (;;) {
        left.read(leftBuffer.data(), static_cast<std::streamsize>(leftBuffer.size()));
        right.read(rightBuffer.data(), static_cast<std::streamsize>(rightBuffer.size()));
        if (left.bad() || right.bad() ||
            (left.fail() && !left.eof()) || (right.fail() && !right.eof())) {
            throw std::runtime_error("Failed while comparing build files.");
        }

        const std::streamsize leftCount = left.gcount();
        const std::streamsize rightCount = right.gcount();
        if (leftCount != rightCount ||
            !std::equal(leftBuffer.begin(), leftBuffer.begin() + leftCount,
                        rightBuffer.begin())) {
            return false;
        }
        if (left.eof() || right.eof()) {
            return left.eof() && right.eof();
        }
    }
}

bool isProgressOutput(const std::string& message) {
    std::string normalized = message;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    static const std::regex percentage(R"(\b\d+%\s*\|)");
    return std::regex_search(message, percentage) ||
           normalized.find("it/s") != std::string::npos ||
           normalized.find("s/it") != std::string::npos ||
           (normalized.find("epoch") != std::string::npos &&
            message.find('%') != std::string::npos);
}

bool shouldDisplayLiveOutput(const std::string& stage, const std::string& message) {
    const auto first = message.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return false;
    const auto last = message.find_last_not_of(" \t\r\n");
    const std::string text = message.substr(first, last - first + 1);
    std::string normalized = text;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });

    static const std::regex errorPattern(R"(\b(error|fail|failure|failed|exception|traceback)\b)",
                                         std::regex_constants::icase);
    if (std::regex_search(text, errorPattern)) return true;
    if (stage == "train" && text.starts_with("{") &&
        (text.find("'train_runtime':") != std::string::npos ||
         text.find("\"train_runtime\":") != std::string::npos ||
         (text.find("loss") != std::string::npos &&
          text.find("grad_norm") != std::string::npos &&
          text.find("learning_rate") != std::string::npos &&
          text.find("epoch") != std::string::npos))) {
        return false;
    }

    static const std::array<std::string, 11> excluded{
        "unsloth:", "unsloth zoo", "tokenizing", "filter:", "building labels",
        "warmup_ratio", "num examples =", "batch size per device",
        "gradient accumulation steps", "xformers", "torch.compile",
    };
    if (std::any_of(excluded.begin(), excluded.end(), [&](const std::string& token) {
            return normalized.find(token) != std::string::npos;
        }) || normalized.find("cuda usable") != std::string::npos ||
        normalized.find("cuda built") != std::string::npos) {
        return false;
    }

    const bool tagged = text.starts_with("[INFO]") || text.starts_with("[WARN]") ||
                        text.starts_with("[ERROR]");
    if (tagged) {
        static const std::array<std::string, 10> important{
            "loading model", "loading tokenizer", "training for",
            "assistant-only loss labels verified", "saving", "export",
            "selected", "main model", "merging", "initializing",
        };
        if (std::any_of(important.begin(), important.end(), [&](const std::string& token) {
                return normalized.find(token) != std::string::npos;
            })) {
            return true;
        }
        if (normalized.find("unsloth") != std::string::npos ||
            normalized.find("xformers") != std::string::npos ||
            normalized.find("torch") != std::string::npos ||
            normalized.find("transformers") != std::string::npos ||
            normalized.find("cuda") != std::string::npos) {
            return false;
        }
        return true;
    }

    static const std::array<std::string, 12> keywords{
        "epoch", "step", "loss", "grad", "learning rate", "lr",
        "saving", "progress", "export", "main model", "loading model", "training",
    };
    return std::any_of(keywords.begin(), keywords.end(), [&](const std::string& token) {
        return normalized.find(token) != std::string::npos;
    }) || isProgressOutput(text);
}

std::vector<SelectorAction> parseDatasetNumber(const std::string& input,
                                               std::size_t directoryCount,
                                               std::size_t fileCount) {
    if (input.empty() || !std::all_of(input.begin(), input.end(), [](unsigned char ch) {
            return std::isdigit(ch);
        })) {
        return {};
    }
    try {
        std::size_t consumed = 0;
        const auto selection = std::stoull(input, &consumed);
        if (consumed != input.size()) return {};
        if (selection == 0) return {{'0', {}}};
        if (selection <= directoryCount) return {{'d', std::to_string(selection)}};
        if (selection <= directoryCount + fileCount)
            return {{'f', std::to_string(selection - directoryCount)}};
    } catch (const std::exception&) {
    }
    return {};
}

std::vector<SelectorAction> parseWorkspaceSequence(const std::string& input) {
    std::vector<SelectorAction> actions;
    if (input.empty()) return actions;
    for (const char character : input) {
        if (character == 'u' || character == 'U') {
            actions.push_back({'u', {}});
        } else if (character >= '0' && character <= '9') {
            actions.push_back({'d', std::string(1, character)});
        } else {
            return {};
        }
    }
    return actions;
}

std::vector<SelectorAction> parseDatasetSequence(const std::string& input) {
    std::vector<SelectorAction> actions;
    std::size_t offset = 0;
    while (offset < input.size()) {
        const char kind = static_cast<char>(
            std::tolower(static_cast<unsigned char>(input[offset++])));
        if (kind == 'u' || kind == '0') {
            actions.push_back({kind, {}});
            continue;
        }
        if (kind != 'd' && kind != 'f') return {};
        const std::size_t start = offset;
        while (offset < input.size() &&
               std::isdigit(static_cast<unsigned char>(input[offset]))) {
            ++offset;
        }
        if (start == offset) return {};
        actions.push_back({kind, input.substr(start, offset - start)});
    }
    return actions;
}

std::map<std::string, std::string> parseSettingsJson(const std::string& input) {
    std::map<std::string, std::string> result;
    std::size_t offset = 0;
    skipWhitespace(input, offset);
    if (offset >= input.size() || input[offset++] != '{') {
        throw std::runtime_error("Settings file must contain a JSON object.");
    }
    skipWhitespace(input, offset);
    while (offset < input.size() && input[offset] != '}') {
        const std::string key = parseString(input, offset);
        skipWhitespace(input, offset);
        if (offset >= input.size() || input[offset++] != ':') {
            throw std::runtime_error("Expected ':' after a settings key.");
        }
        skipWhitespace(input, offset);
        if (offset < input.size() && input[offset] == '"') {
            result[key] = parseString(input, offset);
        } else {
            skipValue(input, offset);
        }
        skipWhitespace(input, offset);
        if (offset < input.size() && input[offset] == ',') {
            ++offset;
            skipWhitespace(input, offset);
        } else {
            break;
        }
    }
    if (offset >= input.size() || input[offset] != '}') {
        throw std::runtime_error("Settings object is incomplete.");
    }
    return result;
}

}  // namespace aarforge

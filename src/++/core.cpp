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
           (input[offset] == ' ' || input[offset] == '\t' ||
            input[offset] == '\n' || input[offset] == '\r')) {
        ++offset;
    }
}

unsigned int parseHexCodeUnit(const std::string& input, std::size_t& offset) {
    if (offset + 4 > input.size()) {
        throw std::runtime_error("Incomplete Unicode escape in settings.");
    }
    unsigned int codeUnit = 0;
    for (int i = 0; i < 4; ++i) {
        const char digit = input[offset++];
        codeUnit <<= 4;
        if (digit >= '0' && digit <= '9') codeUnit += digit - '0';
        else if (digit >= 'a' && digit <= 'f') codeUnit += digit - 'a' + 10;
        else if (digit >= 'A' && digit <= 'F') codeUnit += digit - 'A' + 10;
        else throw std::runtime_error("Invalid Unicode escape in settings.");
    }
    return codeUnit;
}

void appendUtf8(std::string& output, unsigned int codepoint) {
    if (codepoint <= 0x7f) {
        output.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7ff) {
        output.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint <= 0xffff) {
        output.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        output.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}

void skipValue(const std::string& input, std::size_t& offset);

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
        if (static_cast<unsigned char>(current) < 0x20) {
            throw std::runtime_error("Unescaped control character in settings string.");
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
                const unsigned int first = parseHexCodeUnit(input, offset);
                if (first >= 0xd800 && first <= 0xdbff) {
                    if (offset + 2 > input.size() || input[offset] != '\\' ||
                        input[offset + 1] != 'u') {
                        throw std::runtime_error("High surrogate is missing its low surrogate in settings.");
                    }
                    offset += 2;
                    const unsigned int second = parseHexCodeUnit(input, offset);
                    if (second < 0xdc00 || second > 0xdfff) {
                        throw std::runtime_error("Invalid low surrogate in settings.");
                    }
                    appendUtf8(value, 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00));
                } else if (first >= 0xdc00 && first <= 0xdfff) {
                    throw std::runtime_error("Unexpected low surrogate in settings.");
                } else {
                    appendUtf8(value, first);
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
    if (input[offset] == '{') {
        ++offset;
        skipWhitespace(input, offset);
        if (offset < input.size() && input[offset] == '}') {
            ++offset;
            return;
        }
        while (offset < input.size()) {
            static_cast<void>(parseString(input, offset));
            skipWhitespace(input, offset);
            if (offset >= input.size() || input[offset++] != ':') {
                throw std::runtime_error("Expected ':' in nested settings object.");
            }
            skipValue(input, offset);
            skipWhitespace(input, offset);
            if (offset < input.size() && input[offset] == '}') {
                ++offset;
                return;
            }
            if (offset >= input.size() || input[offset++] != ',') {
                throw std::runtime_error("Expected ',' or '}' in nested settings object.");
            }
            skipWhitespace(input, offset);
        }
        throw std::runtime_error("Unterminated nested JSON object in settings.");
    }
    if (input[offset] == '[') {
        ++offset;
        skipWhitespace(input, offset);
        if (offset < input.size() && input[offset] == ']') {
            ++offset;
            return;
        }
        while (offset < input.size()) {
            skipValue(input, offset);
            skipWhitespace(input, offset);
            if (offset < input.size() && input[offset] == ']') {
                ++offset;
                return;
            }
            if (offset >= input.size() || input[offset++] != ',') {
                throw std::runtime_error("Expected ',' or ']' in nested settings array.");
            }
            skipWhitespace(input, offset);
        }
        throw std::runtime_error("Unterminated nested JSON array in settings.");
    }

    if (input.compare(offset, 4, "true") == 0) {
        offset += 4;
        return;
    }
    if (input.compare(offset, 5, "false") == 0 ||
        input.compare(offset, 4, "null") == 0) {
        offset += input[offset] == 'f' ? 5 : 4;
        return;
    }

    const std::size_t start = offset;
    if (input[offset] == '-') ++offset;
    if (offset < input.size() && input[offset] == '0') {
        ++offset;
    } else {
        const std::size_t integerStart = offset;
        while (offset < input.size() && std::isdigit(static_cast<unsigned char>(input[offset])))
            ++offset;
        if (integerStart == offset) throw std::runtime_error("Invalid JSON value in settings.");
    }
    if (offset < input.size() && input[offset] == '.') {
        ++offset;
        const std::size_t fractionStart = offset;
        while (offset < input.size() && std::isdigit(static_cast<unsigned char>(input[offset])))
            ++offset;
        if (fractionStart == offset) throw std::runtime_error("Invalid JSON number in settings.");
    }
    if (offset < input.size() && (input[offset] == 'e' || input[offset] == 'E')) {
        ++offset;
        if (offset < input.size() && (input[offset] == '+' || input[offset] == '-')) ++offset;
        const std::size_t exponentStart = offset;
        while (offset < input.size() && std::isdigit(static_cast<unsigned char>(input[offset])))
            ++offset;
        if (exponentStart == offset) throw std::runtime_error("Invalid JSON number in settings.");
    }
    if (start == offset) throw std::runtime_error("Invalid JSON value in settings.");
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
        if (offset < input.size() && input[offset] == '}') break;
        if (offset >= input.size() || input[offset++] != ',') {
            throw std::runtime_error("Expected ',' or '}' after a settings value.");
        }
        skipWhitespace(input, offset);
        if (offset < input.size() && input[offset] == '}')
            throw std::runtime_error("Trailing comma in settings object.");
    }
    if (offset >= input.size() || input[offset] != '}') {
        throw std::runtime_error("Settings object is incomplete.");
    }
    ++offset;
    skipWhitespace(input, offset);
    if (offset != input.size()) {
        throw std::runtime_error("Unexpected data after settings object.");
    }
    return result;
}

}  // namespace aarforge

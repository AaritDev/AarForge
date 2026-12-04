#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace aarforge {

struct SelectorAction {
    char kind;
    std::string value;
};

std::string jsonEscape(const std::string& value);
bool sameFileContents(const std::filesystem::path& left,
                      const std::filesystem::path& right);
std::vector<SelectorAction> parseWorkspaceSequence(const std::string& input);
std::vector<SelectorAction> parseDatasetSequence(const std::string& input);
std::map<std::string, std::string> parseSettingsJson(const std::string& input);

}  // namespace aarforge

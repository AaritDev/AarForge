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
bool shouldDisplayLiveOutput(const std::string& stage, const std::string& message);
bool isProgressOutput(const std::string& message);
std::vector<SelectorAction> parseDatasetNumber(const std::string& input,
                                               std::size_t directoryCount,
                                               std::size_t fileCount);
std::vector<SelectorAction> parseWorkspaceSequence(const std::string& input);
std::vector<SelectorAction> parseDatasetSequence(const std::string& input);
std::map<std::string, std::string> parseSettingsJson(const std::string& input);

}  // namespace aarforge

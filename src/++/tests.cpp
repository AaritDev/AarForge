#include "core.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <chrono>

int main() {
    using aarforge::parseDatasetSequence;
    using aarforge::parseSettingsJson;
    using aarforge::parseWorkspaceSequence;

    const auto workspace = parseWorkspaceSequence("uu310");
    assert(workspace.size() == 5);
    assert(workspace[0].kind == 'u');
    assert(workspace[2].value == "3");
    assert(workspace[4].value == "0");
    assert(parseWorkspaceSequence("uux").empty());

    const auto dataset = parseDatasetSequence("uud2f1");
    assert(dataset.size() == 4);
    assert(dataset[0].kind == 'u');
    assert(dataset[2].kind == 'd' && dataset[2].value == "2");
    assert(dataset[3].kind == 'f' && dataset[3].value == "1");
    assert(parseDatasetSequence("d").empty());

    const auto settings = parseSettingsJson(
        R"({"schema_version":1,"bot_name":"bot","system_prompt":"line\nquote: \"ok\""})");
    assert(settings.at("bot_name") == "bot");
    assert(settings.at("system_prompt") == "line\nquote: \"ok\"");
    assert(aarforge::jsonEscape("a\nb") == "a\\nb");

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("aarforge-tests-" + std::to_string(unique));
    std::filesystem::create_directories(directory);
    const std::filesystem::path first = directory / "first";
    const std::filesystem::path same = directory / "same";
    const std::filesystem::path different = directory / "different";
    std::ofstream(first, std::ios::binary) << "packaged build";
    std::ofstream(same, std::ios::binary) << "packaged build";
    std::ofstream(different, std::ios::binary) << "workspace build";
    assert(aarforge::sameFileContents(first, same));
    assert(!aarforge::sameFileContents(first, different));
    std::filesystem::remove_all(directory);
}

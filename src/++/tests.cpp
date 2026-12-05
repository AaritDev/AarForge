#include "core.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <cstdlib>

int main() {
    using aarforge::parseDatasetSequence;
    using aarforge::parseDatasetNumber;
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
    const auto selectedDirectory = parseDatasetNumber("2", 2, 3);
    assert(selectedDirectory.size() == 1 && selectedDirectory[0].kind == 'd' &&
           selectedDirectory[0].value == "2");
    const auto selectedFile = parseDatasetNumber("4", 2, 3);
    assert(selectedFile.size() == 1 && selectedFile[0].kind == 'f' &&
           selectedFile[0].value == "2");
    const auto manualDataset = parseDatasetNumber("0", 2, 3);
    assert(manualDataset.size() == 1 && manualDataset[0].kind == '0');
    assert(parseDatasetNumber("6", 2, 3).empty());

    const auto settings = parseSettingsJson(
        R"({"schema_version":1,"bot_name":"bot","system_prompt":"line\nquote: \"ok\""})");
    assert(settings.at("bot_name") == "bot");
    assert(settings.at("system_prompt") == "line\nquote: \"ok\"");
    assert(aarforge::jsonEscape("a\nb") == "a\\nb");

    char temporaryDirectory[] = "/tmp/aarforge-tests-XXXXXX";
    const char* createdDirectory = mkdtemp(temporaryDirectory);
    assert(createdDirectory != nullptr);
    const std::filesystem::path directory(createdDirectory);
    const std::filesystem::path first = directory / "first";
    const std::filesystem::path same = directory / "same";
    const std::filesystem::path different = directory / "different";
    std::ofstream(first, std::ios::binary) << "packaged build";
    std::ofstream(same, std::ios::binary) << "packaged build";
    std::ofstream(different, std::ios::binary) << "workspace build";
    assert(aarforge::sameFileContents(first, same));
    assert(!aarforge::sameFileContents(first, different));
    std::filesystem::remove_all(directory);

    assert(!aarforge::shouldDisplayLiveOutput("train", "Unsloth: Will patch your computer"));
    assert(!aarforge::shouldDisplayLiveOutput("train", "[INFO] PyTorch 2.14.1 | CUDA 13.0"));
    assert(aarforge::shouldDisplayLiveOutput("train", "[INFO] Loading tokenizer for model"));
    assert(!aarforge::shouldDisplayLiveOutput(
        "train", "{'loss': 0.1, 'grad_norm': 1.0, 'learning_rate': 0.001, 'epoch': 1}"));
    assert(aarforge::shouldDisplayLiveOutput("export", "[ERROR] Export failed"));
    assert(aarforge::isProgressOutput(" 12%|██        | 12/100 [00:01<00:09, 8.5it/s]"));
}

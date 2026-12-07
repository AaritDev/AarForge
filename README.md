<div align="center">
  <img src="./assets/logo.png" alt="AarForge Logo" height=250 width=250>
</div>

<h1 align="center">AarForge</h1>

<p align="center">
  <b> Your conversational JSONL goes in. Your fine-tuned GGUF model comes out. </b>
</p>

<p align="center">
  <a href="https://github.com/AaritDev/AarForge/">
    <img src="https://img.shields.io/badge/github-repo-blue?logo=github" alt="Github Repo">
  </a>
  <a href="https://www.python.org/">
    <img src="https://img.shields.io/badge/python-3.12%20%7C%203.13-blue.svg" alt="Python 3.12 and 3.13">
  </a>
  <a href="https://www.gnu.org/licenses/gpl-3.0">
    <img src="https://img.shields.io/badge/License-GPLv3-blue.svg" alt="License: GPL v3">
  </a>
  <a href="https://ollama.com/">
    <img src="https://img.shields.io/badge/Ollama-Integration-orange.svg" alt="Ollama">
  </a>
  <a href="https://unsloth.ai/">
    <img src="https://img.shields.io/badge/Powered%20by-Unsloth-red.svg" alt="Powered by Unsloth">
  </a>
</p>

AarForge is an opinionated local LLM fine-tuning and deployment pipeline that transforms conversational JSONL datasets into fine-tuned GGUF models, ready to run locally with Ollama.

Built around Unsloth, LoRA, 4-bit quantization, and Hugging Face tools, AarForge makes local LLM fine-tuning more accessible on NVIDIA consumer GPUs (and potentially your AMD ones too, potentially).

No massive infrastructure. No complicated cloud setup. Just your GPU, your dataset, and a questionable amount of patience.

## Features

- **Automated Setup:** Creates a Python virtual environment and installs the required dependencies.
- **4-bit Fine-tuning:** Uses Unsloth and BitsAndBytes to reduce GPU memory requirements.
- **Conversational JSONL:** Supports OpenAI-style datasets containing `system`, `user`, and `assistant` messages.
- **LoRA Fine-tuning:** Trains lightweight adapters instead of updating the entire base model.
- **GGUF Export:** Merges and exports the fine-tuned model into GGUF format.
- **Ollama Integration:** Generates an Ollama Modelfile and deploys a local model when Ollama is installed and reachable; training and export can complete without Ollama.

## Requirements

- **Operating system:** Linux x86-64 or Windows 11 x64. Both are supported platforms; Windows releases include native x86-64 executables.
- **Setup tools:** Linux setup needs Bash and standard command-line utilities. Windows setup uses PowerShell and the prebuilt Windows release ZIP; building from a Windows source checkout requires MinGW-w64 `g++`.
- **Network:** Internet access to download UV, Python packages, and the selected Hugging Face model.
- **GPU:** NVIDIA with a compatible CUDA/PyTorch setup is supported on Linux and Windows. AMD support is experimental, is not guaranteed, and requires a compatible ROCm GPU, driver, and PyTorch build. See the [Unsloth AMD guide](https://unsloth.ai/docs/get-started/install/amd) and [AMD ROCm compatibility documentation](https://rocm.docs.amd.com/projects/radeon-ryzen/en/latest/docs/compatibility/compatibilityrad/compatibility.html).
- **Memory:** 6 GB or more of VRAM is a rough recommendation; the actual requirement depends on the model, context length, and training settings.
- **Disk:** Plan for at least 20 GB free to start. Model weights, package downloads, training artifacts, and export files can require substantially more. AarForge limits retained run artifacts, but it does not clear Python, Hugging Face, or Ollama data stored outside its run folders.
- **GGUF export tools:** Linux needs `git`, `cmake`, `make`, and a C++ compiler. Windows needs Git, CMake, Ninja, and Visual Studio C++ Build Tools. Setup warns about missing tools; GGUF export may fail without them.

Linux workspace setup creates a Python 3.13 environment by default and can reuse Python 3.10–3.13 environments. Windows setup uses Python 3.12 for CUDA and experimental ROCm packages; it only reuses Python 3.12 environments.

## Installation

### 1. Download AarForge

```bash
git clone https://github.com/AaritDev/AarForge.git
cd AarForge
```

Alternatively, download the matching ZIP from a published GitHub Release and follow its included `Install.md`. Releases provide x86-64 Linux, 32-bit x86 Linux, and native Windows 11 x64 packages; the 32-bit Linux package requires a system capable of running 32-bit executables. Contributor build and release details are in [`development.md`](./development.md).

### 2. Install the AarForge commands (Linux)

```bash
./setup.sh
```

For the recommended user install, press **Enter** at the first prompt. AarForge installs under `~/.local`. If `~/.local/bin` is not on `PATH`, setup offers to add command aliases to your shell startup files; open a new terminal afterward.

To choose a different prefix, select option **2** and use the directory selector. Enter a folder number to open it, `0` to choose the current directory, `u` to move to its parent, `n` to create a folder, or `m` to enter a path. Existing chained navigation keys such as `uu310` still work.

To select a prefix without using the directory browser, or to see the available setup options:

```bash
./setup.sh --prefix "$HOME/.local"
./setup.sh --prefix "$HOME/.local" --version 1.0.0
./setup.sh --help
```

The setup script can also be launched from another working directory by using its full path.

### Windows 11 x64

Download and extract `AarForge-windows-x86-64.zip` from a GitHub Release, then run `setup.ps1` from PowerShell:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\setup.ps1
```

By default, setup installs under `%LOCALAPPDATA%\AarForge`, creates versioned `aarforge-install.cmd` and `aarforge-build.cmd` commands, and offers to add their folder to your user PATH. AarForge itself installs for your user and does not require administrator rights. Open a new PowerShell window after adding PATH.

Create and install a workspace, then train:

```powershell
mkdir C:\AarForgeWorkspace
cd C:\AarForgeWorkspace
aarforge-install.cmd
aarforge-build.cmd
```

Alternatively, run `.\build.exe` from that workspace. Windows NVIDIA support uses CUDA PyTorch. AMD ROCm on Windows is experimental and may not work with every Radeon card, driver, or model. Ollama is optional; setup offers to install it through `winget` when available.

The installer and build CLI use the AarForge palette in interactive terminals. Set `NO_COLOR` to disable ANSI colors; redirected output stays uncolored.

### 3. Install a workspace (Linux)

```bash
mkdir -p ~/AarForgeWorkspace
cd ~/AarForgeWorkspace
aarforge-install
```

Press **Enter** to use the current directory, choose option **2** to browse for another workspace, or enter a workspace path. In the browser, enter a folder number to open it, `0` to choose the current directory, `u` to move to its parent, `n` to create a folder, or `m` to enter a path. Existing chained navigation keys such as `uu310` still work. The installer prepares the Python environment, installs and checks dependencies, runs an accelerator preflight, and creates `sample_dataset.jsonl` if it does not already exist. If an existing `.venv` uses an unsupported Python version, AarForge offers to preserve it under a timestamped backup name before creating a new environment. If the workspace already has a different `build` program, the installer asks before replacing it; declining leaves the existing file untouched and cancels installation.

When both NVIDIA and AMD devices are detected, choose which backend to use. If no accelerator is detected, setup can still complete, but training requires a compatible GPU. If Ollama is not installed, the installer offers to install it; declining does not prevent training or export.

### 4. Train

Run the builder from the workspace:

```bash
aarforge-build
```

Or specify the workspace from anywhere:

```bash
aarforge-build --workspace ~/AarForgeWorkspace
```

## Dataset Format

AarForge uses **OpenAI-style conversational JSONL**.

Each non-empty line in your `.jsonl` file must contain one valid JSON object with a top-level `messages` array. Blank lines are ignored.

Each conversation must contain exactly one system message followed by alternating user and assistant messages, ending with an assistant response. Every message contains:

- `role`: The message speaker (`system`, `user`, or `assistant`).
- `content`: The message text.

### Example Dataset

```json
{"messages": [{"role": "system", "content": "You are a helpful assistant."}, {"role": "user", "content": "Hello."}, {"role": "assistant", "content": "Hello! How can I help?"}]}
{"messages": [{"role": "system", "content": "You are a helpful assistant."}, {"role": "user", "content": "What is 2 + 2?"}, {"role": "assistant", "content": "2 + 2 = 4."}]}
```

### Important Dataset Rules

- Each non-empty line represents one independent conversation and must be valid JSON.
- The JSON object must contain only the `messages` property.
- `messages` must be a non-empty array. Each message must contain only `role` and `content`.
- The first message must have the `system` role. After it, roles must alternate `user`, `assistant`, ending with `assistant`.
- `content` must be non-empty text. Supported roles are `system`, `user`, and `assistant`.
- Conversations must fit within the selected maximum context length.

The system message supplies the instructions for that conversation. User and assistant messages provide the examples used during fine-tuning.

Save your dataset with a `.jsonl` extension.

For example:

```text
my_dataset.jsonl
```

**A small tip:** Quality matters more than quantity. A thousand well-written examples are generally more useful than ten thousand conversations that look like they were generated during a caffeine overdose.

## Usage

Run the global builder from your workspace:

```bash
cd ~/AarForgeWorkspace
aarforge-build
```

Or run it from anywhere by specifying the workspace:

```bash
aarforge-build --workspace ~/AarForgeWorkspace
```

The wizard lets you select an existing model or create a new one, choose a JSONL dataset, and configure training. Saved model names use lowercase letters, digits, periods, underscores, and hyphens (up to 64 characters). Choose an existing model from the list to replace its run, or choose `n` to create a new model.

| Setting | Description |
|---|---|
| Model name | Name used for run artifacts and Ollama deployment. |
| Dataset | Conversational JSONL file. |
| Base model | Hugging Face model ID or existing local model directory. Default: `huihui-ai/Llama-3.2-3B-Instruct-abliterated`. |
| Training epochs | Number of passes through the dataset. Default: `3`. |
| Training steps | Maximum optimizer steps. Default: `60`; enter `0` to train by epochs instead. |
| Maximum sequence length | Context length in tokens. Default: `2048`; accepted values are 128–131072. |
| Ollama temperature | Inference temperature from 0.0 to 2.0. Default: `0.7`. |
| Ollama system prompt | Inference prompt written to the generated Modelfile. Defaults to AarForge's helpful-assistant prompt. |

Press Enter to accept a displayed default. Training settings are shared across the workspace. The dataset selector lists folders and `.jsonl` files: enter a number to open a folder or select a dataset, `u` to move up, or `0` to enter a path manually. Existing `d`/`f` shortcuts and chained actions such as `uud2f1` remain supported.

At the Review prompt, answering `n` lets you either re-enter the dataset and training parameters (`r`) or quit (`q`). Pressing Enter at this follow-up prompt quits.

Every run snapshots its selected dataset as `dataset.jsonl`, so it can still be reused if the original file moves. Runs and logs are grouped by model under `AarForge/Runs/<model-name>/` and `AarForge/Logs/<model-name>/`. After the new run passes environment, device, and dataset preflight, AarForge removes that model's previous run artifacts; the old and new run folders can coexist temporarily during preflight. If preflight fails, the old run is preserved and a partial new folder may remain. Up to 30 run-log directories are retained per model. These limits apply only to AarForge run and log folders, not the Python environment, Hugging Face cache, or Ollama's model storage.

The build pipeline checks dependencies and the GPU, validates the dataset, fine-tunes a LoRA adapter, and exports Q4_K_M GGUF files. AarForge keeps full subprocess output in the run log while showing selected milestones and live progress in the terminal; long training and export stages periodically show a status notice. If Ollama is installed and reachable, AarForge creates and verifies the model; replacing an existing Ollama model requires confirmation. The generated `Modelfile` references the exported GGUF file(s) directly, so AarForge does not need hard links or duplicate model files. Without Ollama, training and export still complete, and the GGUF files and generated `Modelfile` remain in the run directory.

When deployment succeeds, run your model with:

```bash
ollama run my_custom_bot
```

Replace `my_custom_bot` with your chosen model name.

## Workspace layout

An installed workspace contains files similar to:

```text
workspace/
├── .venv/                 # Scripts\python.exe on Windows; bin/python on Linux
├── build                  # build.exe on Windows
├── sample_dataset.jsonl
└── AarForge/
    ├── settings.json
    ├── runtime.json
    ├── worker.py
    ├── Models/
    ├── Logs/
    │   └── <model-name>/
    │       └── <run-code>/
    │           ├── events.jsonl
    │           ├── report.json
    │           └── settings.json
    └── Runs/
        └── <model-name>/
            └── <latest-run-code>/
                ├── dataset.jsonl
                ├── adapter/
                ├── gguf/
                ├── training_metadata.json
                └── Modelfile
```

The workspace root also contains `.venv/`, the `build` command, and `sample_dataset.jsonl`. Settings in `AarForge/settings.json` are shared across models in that workspace; `runtime.json` records the selected GPU backend. `events.jsonl` stores timestamped stage messages, `report.json` summarizes the run, and `settings.json` captures the settings used for that run. Run cleanup and log retention follow the rules described in [Usage](#usage).

Contributor instructions, including how to build, test, and create a release package, are in [`development.md`](./development.md).

## Troubleshooting

- **Command not found after setup:** Open a new terminal if setup added aliases. Otherwise, make sure the install prefix's `bin/` directory is on `PATH` or run the command by its full path.
- **Command not found on Windows:** Open a new PowerShell window if setup added AarForge to your user PATH. Otherwise, run the printed full path to `aarforge-install.cmd` or `aarforge-build.cmd`.
- **Setup cannot build AarForge:** On Linux, install `make` and a C++20 compiler, then rerun `./setup.sh`. On Windows source checkouts, install MinGW-w64 and rerun `.\setup.ps1`; release ZIPs already include Windows binaries.
- **Dependency or Python preflight fails:** Rerun `aarforge-install` in the workspace and review the reported package or environment error. Do not delete a `.venv.backup-*` directory until you no longer need the preserved environment.
- **GPU preflight fails:** Confirm the NVIDIA driver is available to `nvidia-smi`, or (for AMD) that a compatible ROCm driver and PyTorch setup are available. AMD support is experimental and is not guaranteed.
- **GGUF export fails:** On Linux, install `git`, `cmake`, `make`, and a C++ compiler. On Windows, install Git, CMake, Ninja, and Visual Studio 2022 Build Tools with the Desktop development with C++ workload. AarForge checks these tools and the GGUF Python packages before training. If the check reports missing packages after updating AarForge, rerun `aarforge-install.cmd` in the workspace before training again; see the Windows install guide for tool setup.
- **Ollama is unavailable:** Training and GGUF export can still finish. Install and start Ollama later, then use the generated `Modelfile` to create the model.

## Technology Stack

AarForge builds on several excellent open-source projects:

- [Unsloth](https://github.com/unslothai/unsloth) — Efficient LLM fine-tuning.
- [PyTorch](https://pytorch.org/) — GPU-accelerated model training.
- [Hugging Face Transformers](https://github.com/huggingface/transformers) — Model and tokenizer management.
- [TRL](https://github.com/huggingface/trl) — Supervised fine-tuning.
- [Datasets](https://github.com/huggingface/datasets) — Dataset loading and processing.
- [PEFT](https://github.com/huggingface/peft) — Parameter-efficient fine-tuning.
- [BitsAndBytes](https://github.com/bitsandbytes-foundation/bitsandbytes) — 4-bit quantization and quantized model loading.
- [GGUF](https://github.com/ggml-org/ggml) — Quantized model export format.
- [Astral UV](https://github.com/astral-sh/uv) — Fast Python package and environment management.
- [Ollama](https://ollama.com) — Local model deployment and inference.

## Limitations

- NVIDIA GPUs with compatible CUDA are the properly supported configuration. AMD ROCm support is not guaranteed and may depend on GPU, driver, and model compatibility.
- Training performance depends heavily on available VRAM.
- Not every Hugging Face model architecture is necessarily supported.
- GGUF conversion compatibility depends on the selected base model.
- Fine-tuning quality depends on dataset quality and training configuration.

## Acknowledgments

AarForge wouldn't exist without the work of the Unsloth, Hugging Face, and Ollama communities.

A big thank you to everyone building and maintaining the tools that make local AI development possible.

Base models retain their respective licenses and usage restrictions. Make sure to review the applicable model license before using or distributing fine-tuned models.

---

**If you find AarForge useful, consider giving the repository a star!**

It costs you nothing, but it makes me little programmer dopamine receptors go YES.

## LICENSE

> Copyright (C) 2026  Aarit Pandey
> 
> This program is free software: you can redistribute it and/or modify
> it under the terms of the GNU General Public License as published by
> the Free Software Foundation, either version 3 of the License, or
> (at your option) any later version.

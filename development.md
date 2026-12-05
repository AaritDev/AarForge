# AarForge development guide

This guide is for contributors and maintainers working on the AarForge source repository. For user installation and training instructions, see [README.md](./README.md).

## Requirements

For local development and release packaging, use Linux with Bash, `make`, a C++20 compiler (`c++` or `g++`), and Python 3. Release packaging also requires an x86 multilib toolchain (`g++ -m32`) and the MinGW-w64 x86-64 compiler (`x86_64-w64-mingw32-g++`). Creating releases does not upload anything to GitHub.

## Repository layout

```text
AarForge/
├── .gitignore
├── VERSION              # Default project/release version
├── Makefile             # Build, test, install, and clean targets
├── setup.sh             # Installs the global AarForge commands
├── release.sh           # Builds a versioned Linux release package
├── README.md            # User guide
├── development.md       # This contributor guide
├── LICENSE
├── src/
│   ├── ++/              # C++ CLI, tests, and Windows compile-check entry point
│   └── python/          # Training worker and Python tests
├── assets/              # Logo, palette, and other packaged assets
├── legacy/              # Archived shell workflow; not used by current commands
├── builds/<version>/    # Local compiled outputs (git-ignored)
└── release/<version>/   # ZIP and checksum only (git-ignored)
```

## Build and test

From the repository root:

```bash
make test
make python-test
make all
```

`make test` runs the C++ tests, `make python-test` runs the Python unit tests, and `make all` builds the CLI and copies its runtime assets. Build products go into `builds/<version>/`; the default version comes from the root `VERSION` file.

To force a complete rebuild or use a specific version without changing `VERSION`:

```bash
make -B all VERSION=1.2.3
make -B test all python-test VERSION=1.2.3
```

The compiled commands are `builds/<version>/aarforge-install` and `builds/<version>/build`. Use `./setup.sh` when you want to install the global commands; it builds and installs the version in `VERSION` by default. You can override that with `./setup.sh --version 1.2.3`.

Cross-build the 32-bit Linux CLI and run its C++ tests with:

```bash
make -B linux-x86 linux-x86-test
```

Outputs are under `builds/<version>/linux-x86/`. This builds the CLI as 32-bit x86; it does not guarantee that the Python GPU-training dependencies are available for 32-bit Linux.

The Windows x86-64 target is deliberately a compile check, not a Windows AarForge CLI. The current CLI depends on POSIX process, terminal, and file-lock APIs and its setup/workspace flow is Linux/Bash-based. The compile-check executable is produced from shared core code plus a small Windows-specific entry point:

```bash
make -B windows-x86-64
```

It is written to `builds/<version>/windows-x86-64/aarforge-windows-x86-64.exe`. Configure `WINDOWS_CXX` to override the default MinGW compiler.

## Create a release

Run the release script from an interactive terminal (running it from the repository root is recommended):

```bash
./release.sh
```

Enter a `MAJOR.MINOR.PATCH` version at the prompt. Press Enter to use the current `VERSION`. The script only creates packages on Linux x86-64 and:

1. Checks the requested version, Git repository, and that the `v<version>` tag is unused.
2. Runs `make -B test all linux-x86 linux-x86-test windows-x86-64 python-test VERSION=<version>`.
3. Packages Linux x86-64 and 32-bit x86 standalone bundles, plus the Windows compile-check executable.
4. Creates `AarForge-linux-x86-64.zip`, `AarForge-linux-x86.zip`, and `AarForge-windows-x86-64.zip` in `release/<version>/`, each with a matching SHA-256 checksum.
5. Updates the root `VERSION` file after the release package is ready.
6. Creates the annotated tag `v<version>` with the message `Release v<version>`.

The Linux ZIPs each contain a top-level `AarForge/` directory with `setup.sh`, `VERSION`, `LICENSE`, the setup splash asset, and `builds/<version>/` containing `aarforge-install`, `build`, `python/worker.py`, and the CLI splash asset. They do not include repository sources, tests, or development documentation. `setup.sh` recognizes this prebuilt layout and installs the included binaries without compiling them. The 32-bit Linux ZIP contains 32-bit binaries; confirm the target system supports 32-bit x86 executables. The Windows ZIP contains only `aarforge-windows-x86-64.exe`; it is a compile-check artifact and is not the AarForge CLI or a runnable training application.

Each version gets its own directory. If `release/<version>/` already exists, the script stops rather than replacing it; choose a different version or inspect the existing release before taking any manual action. `release/` and `builds/` are git-ignored.

Each `release/<version>/` directory contains only the three platform ZIPs and their matching `.sha256` files; temporary staging files are removed after packaging.

Commit the release source changes and the intended `VERSION` before running the script; the annotated tag points to the current `HEAD`. The script creates the tag locally but does not push it or publish a GitHub Release. After reviewing the output, push the tag and create/publish the GitHub Release separately, attaching `AarForge-linux-x86-64.zip` and its checksum. Publishing the matching tag also makes the corresponding source revision available from GitHub.

### Verify and install a release archive

Before extracting a Linux archive, verify its matching checksum from the release directory. For example:

```bash
sha256sum -c AarForge-linux-x86-64.zip.sha256
```

Extract the ZIP, enter its `AarForge/` directory, and run setup:

```bash
unzip AarForge-linux-x86-64.zip
cd AarForge
./setup.sh
```

Setup installs the global commands under `~/.local` by default. Installing the prebuilt archive requires Linux and the standard utilities used by the setup script, but does not require `make` or a C++ compiler. Installing from a source checkout still builds locally and requires both.

## Archived workflow

[`legacy/`](./legacy/) preserves the previous shell-based workflow for reference. It is not used by the current setup or build commands:

- [`legacy/install.sh`](./legacy/install.sh) — previous workspace installer.
- [`legacy/build.sh`](./legacy/build.sh) — previous training and export wizard.
- [`legacy/capture_output.py`](./legacy/capture_output.py) — log-capture helper used by those scripts.
- `legacy/assets/README/` — screenshots from the previous workflow.

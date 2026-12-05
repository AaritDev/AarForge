# AarForge development guide

This guide is for contributors and maintainers working on the AarForge source repository. For user installation and training instructions, see [README.md](./README.md).

## Requirements

For local development and release packaging, use Linux with Bash, `make`, a C++20 compiler (`c++` or `g++`), and Python 3. The release archive is specifically built for Linux x86-64. Creating it does not upload anything to GitHub.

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
│   ├── ++/              # C++ CLI and tests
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

## Create a release

Run the release script from an interactive terminal (running it from the repository root is recommended):

```bash
./release.sh
```

Enter a `MAJOR.MINOR.PATCH` version at the prompt. Press Enter to use the current `VERSION`. The script only creates packages on Linux x86-64 and:

1. Checks the requested version, Git repository, and that the `v<version>` tag is unused.
2. Runs `make -B test all python-test VERSION=<version>`.
3. Packages the setup script, license, required splash assets, Python worker, and compiled install/build binaries.
4. Creates `release/<version>/AarForge-linux-x86-64.zip` and its SHA-256 checksum.
5. Updates the root `VERSION` file after the release package is ready.
6. Creates the annotated tag `v<version>` with the message `Release v<version>`.

The ZIP contains a top-level `AarForge/` directory with `setup.sh`, `VERSION`, `LICENSE`, the setup splash asset, and `builds/<version>/` containing `aarforge-install`, `build`, `python/worker.py`, and the CLI splash asset. It does not include repository sources, tests, or development documentation. `setup.sh` recognizes this prebuilt layout and installs the included binaries without compiling them.

Each version gets its own directory. If `release/<version>/` already exists, the script stops rather than replacing it; choose a different version or inspect the existing release before taking any manual action. `release/` and `builds/` are git-ignored.

Each `release/<version>/` directory contains only `AarForge-linux-x86-64.zip` and `AarForge-linux-x86-64.zip.sha256`; temporary staging files are removed after packaging.

Commit the release source changes and the intended `VERSION` before running the script; the annotated tag points to the current `HEAD`. The script creates the tag locally but does not push it or publish a GitHub Release. After reviewing the output, push the tag and create/publish the GitHub Release separately, attaching `AarForge-linux-x86-64.zip` and its checksum. Publishing the matching tag also makes the corresponding source revision available from GitHub.

### Verify and install a release archive

Before extracting the archive, verify its checksum from the release directory:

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

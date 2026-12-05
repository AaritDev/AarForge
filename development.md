# AarForge Development Guide

This guide is for contributors and maintainers working on the AarForge source repository. It covers the development environment, repository structure, build and test workflow, installation, and release packaging.

For user installation and training instructions, see [README.md](./README.md).

## Requirements

AarForge development and local builds require:

- Linux with Bash.
- GNU Make (`make`).
- A C++20-compatible compiler (`c++` or `g++`).
- Python 3.

Release packaging additionally requires:

- An x86 multilib toolchain supporting `g++ -m32`.
- MinGW-w64 with the x86-64 compiler (`x86_64-w64-mingw32-g++`).
- Git configured with access to the repository's `origin` remote.
- Permission to push tags to `origin`.

## Repository Layout

```text
AarForge/
├── .gitignore
├── VERSION              # Default project/release version
├── Makefile             # Build, test, install, and clean targets
├── setup.sh             # Installs the global AarForge commands
├── release.sh           # Builds and tags a versioned release
├── README.md            # User guide
├── development.md       # This contributor guide
├── LICENSE
├── src/
│   ├── ++/              # C++ CLI, tests, and Windows compile checks
│   └── python/          # Training worker and Python tests
├── assets/              # Logo, palette, and platform-specific install guides
├── legacy/              # Archived shell workflow; not used by current commands
├── builds/<version>/    # Local compiled outputs (git-ignored)
└── release/<version>/   # Release archives and checksums (git-ignored)
```

## Development Workflow

A typical development workflow consists of:

1. Make changes to the relevant source files.
2. Build the project using the Makefile.
3. Run the available C++ and Python tests.
4. Verify that installation works correctly.
5. Check that generated files and build artifacts are not accidentally committed.
6. Commit your changes.

Use the Makefile as the primary interface for development operations rather than invoking individual build commands manually.

## Building

AarForge uses C++20 for its native CLI.

Ensure that your compiler supports C++20 before building.

The project uses the root `Makefile` to manage compilation and build outputs. Compiled files are stored under:

```text
builds/<version>/
```

These directories are generated locally and are excluded from version control.

## Testing

AarForge contains tests for both its C++ and Python components.

- C++ tests are maintained under `src/++/`.
- Python tests are maintained under `src/python/`.

Run the project's test targets through the root Makefile.

When modifying functionality, update or add tests covering the affected behavior. Verify both components when changes affect their integration.

## Installation

The `setup.sh` script installs the global AarForge commands.

Use the installation workflow documented in [README.md](./README.md) when testing installation from a local development checkout.

Verify that installed commands work correctly before preparing a release.

## Release Packaging

Release packaging is handled by `release.sh`.

The release process:

1. Determines the release version.
2. Builds Linux x86-64, Linux x86, and Windows compile-check binaries.
3. Copies the matching `assets/Install-<platform>.md` to each ZIP as `Install.md`.
4. Generates a SHA-256 checksum for each ZIP.
5. Creates and pushes an annotated Git tag for the release.

Release outputs are stored under:

```text
release/<version>/
```

The release directory contains three ZIP archives and their matching checksums.
The Linux ZIPs include platform-specific install steps. The Windows archive is
only a MinGW compile-check executable and a note that proper Windows support is
coming later; it is not a Windows AarForge app.

**Important:** Release packaging pushes Git tags to `origin`, but does not upload release archives or publish a GitHub Release. Those operations must be performed separately if required.

Ensure that your working tree and release configuration are correct before running the release process.

## Version Management

The root `VERSION` file contains the default project and release version.

Release outputs are organized by version, allowing multiple local builds and release packages to coexist:

```text
builds/<version>/
release/<version>/
```

Keep version information consistent when preparing a release.

Release tags are created by the release script. Avoid manually creating conflicting tags for the same release version.

## Cross-Platform Compilation

AarForge development primarily targets Linux.

Release packaging also includes cross-platform compilation requirements:

- **Linux x86:** Requires a multilib toolchain capable of compiling with `g++ -m32`.
- **Windows x86-64:** Requires MinGW-w64 and `x86_64-w64-mingw32-g++`. This target only verifies a small Windows compile-check executable; the main AarForge CLI is not Windows-compatible yet.

The Windows compilation entry point is maintained under `src/++/`.

These requirements are necessary for release packaging and may not be needed for ordinary development builds.

## Generated Files and Cleanup

The following directories contain generated files:

```text
builds/<version>/
release/<version>/
```

Both are excluded from version control.

Use the Makefile's clean target when you need to remove generated build outputs.

Release packages and checksums should not be committed unless explicitly required by a separate distribution workflow.

## Legacy Code

The `legacy/` directory contains the archived shell-based workflow.

It is retained for reference and historical purposes. Current AarForge commands do not depend on it.

New functionality should be implemented in the current C++ and Python source directories rather than in the legacy workflow.

## Troubleshooting

### C++ compilation fails

Verify that:

- A C++ compiler is installed.
- The compiler supports C++20.
- Required development dependencies are available.

### 32-bit compilation fails

Verify that the x86 multilib toolchain is installed and that `g++ -m32` works.

### Windows compilation fails

Verify that MinGW-w64 is installed and that `x86_64-w64-mingw32-g++` is available in `PATH`.

### Release tag push fails

Verify that:

- The `origin` remote is configured correctly.
- Git authentication is working.
- You have permission to push tags.
- The release tag does not conflict with an existing remote tag.

### Build outputs are inconsistent

Run the Makefile's clean target and rebuild the project.

# Install AarForge (Linux x86, 32-bit)

This package is for 32-bit x86 Linux. Your system needs support for running
32-bit programs.

Extract the ZIP and run setup:

```bash
unzip AarForge-linux-x86.zip
cd AarForge
./setup.sh
```

`setup.sh` installs AarForge under `~/.local` by default:
commands go in `~/.local/bin`, and program files in
`~/.local/lib/aarforge/<version>`. It uses the included 32-bit binaries; no
compiler is needed.

Choose a folder for your training workspace, then run:

```bash
mkdir -p ~/AarForgeWorkspace
cd ~/AarForgeWorkspace
aarforge-install
```

When workspace setup finishes, start training with:

```bash
./build
```

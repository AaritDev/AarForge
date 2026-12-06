# AarForge for Windows x86-64

Requires Windows 11 x64, an NVIDIA GPU with a compatible driver, and internet access.
AMD ROCm support is experimental.

1. Extract the ZIP.
2. Open PowerShell in the extracted `AarForge` folder.
3. Install AarForge for your user:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\setup.ps1
   ```

   Press Enter for the recommended install location. Setup offers to add AarForge
   commands to your user PATH. Open a new PowerShell window if you accept.
4. Choose a workspace and install its Python environment:

   ```powershell
   mkdir C:\AarForgeWorkspace
   cd C:\AarForgeWorkspace
   aarforge-install.cmd
   ```

   If AarForge is already installed in a workspace, run `aarforge-install.cmd`
   there once after updating AarForge so its GGUF export dependencies are installed
   before training.

5. Before your first training run on this machine, install these GGUF export
   tools:

   - Install [Git for Windows](https://git-scm.com/downloads/win). In setup,
     choose **Git from the command line and also from 3rd-party software**.
     If Git is already installed with the Git-Bash-only option, rerun its
     installer and enable this command-line option.
   - Install [CMake](https://cmake.org/download/).
   - Install [Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/).
     In the installer, select the **Desktop development with C++** workload.
   - In PowerShell, install Ninja:

     ```powershell
     winget install --id Ninja-build.Ninja --exact
     ```

   Reopen PowerShell after installation so the tools are available on PATH.
   Git Bash is an optional shell; AarForge does not launch it. AarForge checks
   that `git.exe` is available on PATH and runs it directly.
6. Start training:

   ```powershell
   aarforge-build.cmd
   ```

   Or use `.\build.exe` from the workspace.

Ollama is optional. Training needs a supported GPU and internet access to download
Python packages and the selected Hugging Face model.

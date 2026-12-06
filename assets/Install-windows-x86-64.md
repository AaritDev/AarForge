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

5. Start training:

   ```powershell
   aarforge-build.cmd
   ```

   Or use `.\build.exe` from the workspace.

Ollama is optional. Training needs a supported GPU and internet access to download
Python packages and the selected Hugging Face model.

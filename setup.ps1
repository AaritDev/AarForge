$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Write-Info([string]$Message) {
    Write-Host '[INFO] ' -ForegroundColor DarkCyan -NoNewline
    Write-Host $Message
}

function Write-Success([string]$Message) {
    Write-Host '[OK] ' -ForegroundColor Green -NoNewline
    Write-Host $Message
}

function Confirm-Action([string]$Prompt, [bool]$Default = $true) {
    $suffix = if ($Default) { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $answer = Read-Host "? $Prompt $suffix"
        if ([string]::IsNullOrWhiteSpace($answer)) { return $Default }
        switch ($answer.Trim().ToLowerInvariant()) {
            'y' { return $true }
            'yes' { return $true }
            'n' { return $false }
            'no' { return $false }
            default { Write-Info 'Please answer y or n.' }
        }
    }
}

function Show-Splash([string]$AssetPath, [bool]$Disabled) {
    if ($Disabled -or [Console]::IsOutputRedirected -or $env:NO_COLOR) { return }
    if (Test-Path -LiteralPath $AssetPath -PathType Leaf) {
        [Console]::Write([IO.File]::ReadAllText($AssetPath))
        [Console]::WriteLine()
    }
}

function Get-CommandPath([string]$Name) {
    $command = Get-Command -Name $Name -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($null -eq $command) { return $null }
    return $command.Source
}

function Test-WindowsCompiler([string]$Compiler) {
    if ([string]::IsNullOrWhiteSpace($Compiler)) { return $false }
    $target = & $Compiler '-dumpmachine' 2>$null | Out-String
    if ($LASTEXITCODE -ne 0) { return $false }
    return $target.Trim().ToLowerInvariant() -match '(mingw|msys|w64)'
}

function Invoke-Checked([string]$Executable, [string[]]$Arguments, [string]$Failure) {
    & $Executable @Arguments | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "$Failure (exit code $LASTEXITCODE)." }
}

function Test-PathContains([string]$Value, [string]$Target) {
    if ([string]::IsNullOrWhiteSpace($Value)) { return $false }
    foreach ($entry in $Value.Split(';')) {
        if ([string]::IsNullOrWhiteSpace($entry)) { continue }
        try {
            $candidate = [IO.Path]::GetFullPath($entry.Trim().Trim('"')).TrimEnd('\')
            if ($candidate.Equals($Target.TrimEnd('\'), [StringComparison]::OrdinalIgnoreCase)) {
                return $true
            }
        } catch {
            continue
        }
    }
    return $false
}

function Assert-NotReparsePoint([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return }
    $item = Get-Item -LiteralPath $Path -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing to install through a symbolic link or junction: $Path"
    }
}

function Add-UserPath([string]$Directory) {
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    if (Test-PathContains $userPath $Directory) {
        Write-Info 'The AarForge command directory is already on your user PATH.'
        return
    }
    $newUserPath = if ([string]::IsNullOrWhiteSpace($userPath)) {
        $Directory
    } else {
        "$userPath;$Directory"
    }
    [Environment]::SetEnvironmentVariable('Path', $newUserPath, 'User')
    if (-not (Test-PathContains $env:PATH $Directory)) {
        $env:PATH = "$Directory;$env:PATH"
    }
    Write-Success 'Added AarForge commands to your user PATH.'
    Write-Info 'Open a new terminal before using the commands from other windows.'
}

function Build-WindowsBundle([string]$Root, [string]$Version, [string]$Compiler) {
    $output = Join-Path $Root "builds\$Version\windows-x86-64"
    $pythonOutput = Join-Path $output 'python'
    $assetOutput = Join-Path $output 'assets'
    $testsOutput = Join-Path $output 'tests'
    New-Item -ItemType Directory -Force -Path $pythonOutput, $assetOutput, $testsOutput | Out-Null

    $versionDefine = '-DAARFORGE_VERSION="' + $Version + '"'
    $cliArguments = @(
        '-std=c++20', '-O2', '-Wall', '-Wextra', '-Wpedantic',
        $versionDefine, '-municode',
        (Join-Path $Root 'src\++\main.cpp'),
        (Join-Path $Root 'src\++\core.cpp'),
        '-static', '-o', (Join-Path $output 'aarforge-install.exe')
    )
    Invoke-Checked $Compiler $cliArguments 'AarForge Windows CLI compilation failed'
    Copy-Item -LiteralPath (Join-Path $output 'aarforge-install.exe') `
        -Destination (Join-Path $output 'build.exe') -Force

    $testArguments = @(
        '-std=c++20', '-O2', '-Wall', '-Wextra', '-Wpedantic',
        (Join-Path $Root 'src\++\tests.cpp'),
        (Join-Path $Root 'src\++\core.cpp'),
        '-static', '-o', (Join-Path $testsOutput 'core-tests.exe')
    )
    Invoke-Checked $Compiler $testArguments 'AarForge Windows test compilation failed'
    Invoke-Checked (Join-Path $testsOutput 'core-tests.exe') @() 'AarForge Windows C++ tests failed'

    Copy-Item -LiteralPath (Join-Path $Root 'src\python\worker.py') `
        -Destination (Join-Path $pythonOutput 'worker.py') -Force
    Copy-Item -LiteralPath (Join-Path $Root 'assets\ascii-logo.ans') `
        -Destination (Join-Path $assetOutput 'ascii-logo.ans') -Force
    return $output
}

try {
    $lock = $null
    $scriptPath = (Resolve-Path -LiteralPath $MyInvocation.MyCommand.Path).Path
    $scriptRoot = Split-Path -Parent $scriptPath
    if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
        throw 'setup.ps1 is a Windows installer and must be run on Windows. Use setup.sh on Linux.'
    }
    $version = if ($env:VERSION) { $env:VERSION } else { '' }
    $prefix = if ($env:PREFIX) { $env:PREFIX } else { '' }
    $prefixExplicit = -not [string]::IsNullOrWhiteSpace($prefix)
    $noSplash = $false
    $remaining = @($args)
    for ($index = 0; $index -lt $remaining.Count; $index++) {
        switch -Regex ($remaining[$index]) {
            '^(--help|-h)$' {
                Write-Output 'Usage: setup.ps1 [--prefix DIR] [--version VERSION]'
                Write-Output 'Install AarForge commands for the current Windows user.'
                Write-Output 'Use --prefix DIR to choose an installation root.'
                exit 0
            }
            '^--no-splash$' { $noSplash = $true; continue }
            '^--prefix$' {
                if ($index + 1 -ge $remaining.Count) { throw '--prefix requires a directory.' }
                $index++
                $prefix = $remaining[$index]
                $prefixExplicit = $true
                continue
            }
            '^--prefix=(.*)$' {
                $prefix = $Matches[1]
                $prefixExplicit = $true
                continue
            }
            '^--version$' {
                if ($index + 1 -ge $remaining.Count) { throw '--version requires a version.' }
                $index++
                $version = $remaining[$index]
                continue
            }
            '^--version=(.*)$' {
                $version = $Matches[1]
                continue
            }
            default { throw "Unknown option: $($remaining[$index]). Use --help for usage." }
        }
    }

    if ([string]::IsNullOrWhiteSpace($version)) {
        $versionFile = Join-Path $scriptRoot 'VERSION'
        if (-not (Test-Path -LiteralPath $versionFile -PathType Leaf)) {
            throw "Version file not found: $versionFile"
        }
        $version = (Get-Content -LiteralPath $versionFile -Raw).Trim()
    }
    $versionPattern = '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?(\+[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?$'
    if ($version -notmatch $versionPattern) {
        throw "Invalid version '$version'; expected a version such as 1.2.3 or 1.2.3-beta.2."
    }
    foreach ($required in @('LICENSE', 'assets\ascii-logo.ans')) {
        $requiredPath = Join-Path $scriptRoot $required
        if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
            throw "Required AarForge release file is missing: $requiredPath"
        }
    }

    $splashPath = Join-Path $scriptRoot 'assets\ascii-logo.ans'
    Show-Splash $splashPath $noSplash

    $compiler = Get-CommandPath 'g++'
    $sourceMode = Test-Path -LiteralPath (Join-Path $scriptRoot 'Makefile') -PathType Leaf
    if ($sourceMode) {
        foreach ($required in @(
            'VERSION', 'src\++\main.cpp', 'src\++\core.cpp', 'src\++\core.hpp',
            'src\++\tests.cpp', 'src\python\worker.py', 'assets\ascii-logo.ans'
        )) {
            $requiredPath = Join-Path $scriptRoot $required
            if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
                throw "Required AarForge source file is missing: $requiredPath"
            }
        }
        if ($env:CXX) {
            $compiler = Get-CommandPath $env:CXX
        }
        if (-not $compiler) {
            $compiler = Get-CommandPath 'x86_64-w64-mingw32-g++'
        }
        if (-not $compiler -or -not (Test-WindowsCompiler $compiler)) {
            throw 'A Windows-targeting MinGW-w64 g++ compiler is required to build AarForge from source on Windows.'
        }
        $bundle = Build-WindowsBundle $scriptRoot $version $compiler
    } else {
        $bundle = Join-Path $scriptRoot "builds\$version\windows-x86-64"
        foreach ($required in @(
            'aarforge-install.exe', 'build.exe', 'python\worker.py', 'assets\ascii-logo.ans'
        )) {
            $requiredPath = Join-Path $bundle $required
            if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
                throw "Prebuilt AarForge bundle is incomplete; missing: $requiredPath"
            }
        }
    }

    if ([string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        throw 'LOCALAPPDATA is not set; use --prefix DIR to choose an install location.'
    }
    $defaultPrefix = Join-Path $env:LOCALAPPDATA 'AarForge'
    if (-not $prefixExplicit) {
        Write-Host "`nAarForge / Install location"
        Write-Host "  1) Recommended per-user install: $defaultPrefix"
        Write-Host '  2) Choose a custom location'
        $choice = Read-Host '? Choose [1]'
        if ($choice -eq '2') {
            $prefix = Read-Host '? Installation directory'
            if ([string]::IsNullOrWhiteSpace($prefix)) { throw 'No installation directory selected.' }
        } elseif ([string]::IsNullOrWhiteSpace($choice) -or $choice -eq '1') {
            $prefix = $defaultPrefix
        } else {
            throw 'Choose 1 or 2.'
        }
    }
    $prefix = [Environment]::ExpandEnvironmentVariables($prefix)
    if ($prefix -eq '~') {
        $prefix = $HOME
    } elseif ($prefix.StartsWith('~\') -or $prefix.StartsWith('~/')) {
        $prefix = Join-Path $HOME $prefix.Substring(2)
    }
    if (-not [IO.Path]::IsPathRooted($prefix)) {
        throw "Installation prefix must be an absolute path: $prefix"
    }
    $prefix = [IO.Path]::GetFullPath($prefix)
    $root = [IO.Path]::GetPathRoot($prefix)
    if ($prefix.TrimEnd('\') -eq $root.TrimEnd('\')) {
        throw "Refusing unsafe installation prefix: $prefix"
    }

    $binDirectory = Join-Path $prefix 'bin'
    $versionDirectory = Join-Path $prefix "lib\aarforge\$version"
    foreach ($directory in @(
        $prefix, $binDirectory, (Join-Path $prefix 'lib'),
        (Join-Path $prefix 'lib\aarforge'), $versionDirectory,
        (Join-Path $prefix 'var'), (Join-Path $prefix 'var\lock')
    )) {
        Assert-NotReparsePoint $directory
    }
    New-Item -ItemType Directory -Force -Path $prefix, $binDirectory, (Join-Path $prefix 'var\lock') | Out-Null
    $lockPath = Join-Path $prefix 'var\lock\aarforge-setup.lock'
    try {
        $lock = [IO.File]::Open($lockPath, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    } catch {
        throw "Cannot acquire the AarForge setup lock at $lockPath`: $($_.Exception.Message)"
    }

    foreach ($command in @(
        @{ Name = 'aarforge-install.cmd'; Target = 'aarforge-install.exe' },
        @{ Name = 'aarforge-build.cmd'; Target = 'build.exe' }
    )) {
        $commandPath = Join-Path $binDirectory $command.Name
        if (Test-Path -LiteralPath $commandPath) {
            Assert-NotReparsePoint $commandPath
            $existing = Get-Content -LiteralPath $commandPath -Raw
            $expected = [regex]::Escape('"%~dp0..\lib\aarforge\') +
                '[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?\\' +
                [regex]::Escape($command.Target) + '" %\*'
            if ($existing -notmatch $expected) {
                throw "Refusing to replace an unrelated command: $commandPath"
            }
        }
    }

    Write-Host "`nAarForge / Installing $version"
    Write-Info "Install location: $prefix"
    New-Item -ItemType Directory -Force -Path $versionDirectory | Out-Null
    Copy-Item -Path (Join-Path $bundle '*') -Destination $versionDirectory -Recurse -Force

    $installerCommand = "@echo off`r`n`"%~dp0..\lib\aarforge\$version\aarforge-install.exe`" %*`r`n"
    $builderCommand = "@echo off`r`n`"%~dp0..\lib\aarforge\$version\build.exe`" %*`r`n"
    [IO.File]::WriteAllText((Join-Path $binDirectory 'aarforge-install.cmd'), $installerCommand, [Text.Encoding]::ASCII)
    [IO.File]::WriteAllText((Join-Path $binDirectory 'aarforge-build.cmd'), $builderCommand, [Text.Encoding]::ASCII)

    $installedInstaller = Join-Path $versionDirectory 'aarforge-install.exe'
    $versionOutput = & $installedInstaller --version
    if ($LASTEXITCODE -ne 0 -or $versionOutput -notcontains "AarForge $version") {
        throw 'Installed installer failed its version check.'
    }
    & (Join-Path $versionDirectory 'build.exe') --help | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Installed builder failed its help check.' }

    if (-not (Test-PathContains ([Environment]::GetEnvironmentVariable('Path', 'User')) $binDirectory)) {
        if (Confirm-Action 'Add AarForge commands to your user PATH?' $true) {
            Add-UserPath $binDirectory
        } else {
            Write-Info "Use the full command path: $(Join-Path $binDirectory 'aarforge-install.cmd')"
        }
    }

    Write-Host "`nAarForge / Ready to go"
    Write-Success "AarForge $version is installed."
    Write-Info "Set up a workspace: $(Join-Path $binDirectory 'aarforge-install.cmd')"
    Write-Info 'Train in a workspace: .\build.exe'
    Write-Info "Or train by path: $(Join-Path $binDirectory 'aarforge-build.cmd') --workspace C:\path\to\workspace"
} catch {
    Write-Host "[ERROR] $($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    if ($null -ne $lock) { $lock.Dispose() }
}

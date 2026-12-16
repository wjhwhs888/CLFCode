param([string]$Filter = "*")

# CLFCode script QA: deterministic loopback scenarios. ASCII-only source so
# Windows PowerShell 5.1 can run this file directly without a BOM.
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$script:RepoRoot = Split-Path -Parent $PSScriptRoot
$script:InstallSource = Join-Path $script:RepoRoot "install.ps1"
$script:UpgradeSource = Join-Path $script:RepoRoot "upgrade.ps1"
$script:Fixture = Join-Path $PSScriptRoot "qa_installer_http_fixture.py"
$script:Python = (Get-Command python.exe -ErrorAction Stop).Source
$script:Engine = [Diagnostics.Process]::GetCurrentProcess().MainModule.FileName
$script:EngineName = if ($PSVersionTable.PSEdition -eq "Core") { "Pwsh " + $PSVersionTable.PSVersion } else { "WindowsPowerShell " + $PSVersionTable.PSVersion }
$script:RunRoot = Join-Path ([IO.Path]::GetTempPath()) ("CLFCode_installer_qa_" + [guid]::NewGuid().ToString("N"))
$script:Passed = 0
$script:Failed = 0
$script:Assertions = 0
$script:TotalStarted = Get-Date
$script:CurrentCase = $null
$script:ActiveServers = New-Object System.Collections.ArrayList
$script:Results = New-Object System.Collections.ArrayList
$script:Utf8NoBom = [Text.UTF8Encoding]::new($false)
$script:Utf8Strict = [Text.UTF8Encoding]::new($false, $true)

$realRoot = Join-Path $env:USERPROFILE "CLFCode"
$realExe = Join-Path $realRoot "bin\Release\CLFCode.exe"
$script:RealBefore = [pscustomobject]@{
    UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
    Exists = Test-Path -LiteralPath $realRoot
    ExeHash = if (Test-Path -LiteralPath $realExe) { (Get-FileHash -LiteralPath $realExe -Algorithm SHA256).Hash } else { $null }
    Version = if (Test-Path -LiteralPath (Join-Path $realRoot "VERSION")) { (Get-Content -LiteralPath (Join-Path $realRoot "VERSION") -Raw).Trim() } else { $null }
}

function Assert-True {
    param([bool]$Condition, [string]$Message)
    $script:Assertions++
    if (-not $Condition) { throw "ASSERT: $Message" }
}

function Assert-Equal {
    param($Actual, $Expected, [string]$Message)
    $script:Assertions++
    if ($Actual -ne $Expected) { throw "ASSERT: $Message (expected '$Expected', got '$Actual')" }
}

function Assert-Match {
    param([string]$Text, [string]$Pattern, [string]$Message)
    $script:Assertions++
    if ($Text -notmatch $Pattern) { throw "ASSERT: $Message (pattern '$Pattern')" }
}

function Assert-NotMatch {
    param([string]$Text, [string]$Pattern, [string]$Message)
    $script:Assertions++
    if ($Text -match $Pattern) { throw "ASSERT: $Message (unexpected pattern '$Pattern')" }
}

function New-QaDir {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { New-Item -ItemType Directory -Path $Path -Force | Out-Null }
    return $Path
}

function Start-QaServer {
    param([hashtable]$Routes)
    $dir = New-QaDir (Join-Path $script:CurrentCase ("server-" + [guid]::NewGuid().ToString("N")))
    $cfg = Join-Path $dir "routes.json"
    $portFile = Join-Path $dir "port.txt"
    $stdout = Join-Path $dir "stdout.log"
    $stderr = Join-Path $dir "stderr.log"
    [IO.File]::WriteAllText($cfg, (@{ routes = $Routes } | ConvertTo-Json -Depth 15), $script:Utf8NoBom)
    $p = Start-Process -FilePath $script:Python -ArgumentList @("-I", "-u", $script:Fixture, "--config", $cfg, "--port-file", $portFile) -PassThru -WindowStyle Hidden -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $deadline = (Get-Date).AddSeconds(8)
    while (-not (Test-Path -LiteralPath $portFile)) {
        if ($p.HasExited) {
            $errText = if (Test-Path -LiteralPath $stderr) { Get-Content -LiteralPath $stderr -Raw } else { "" }
            throw "fixture exited early: $errText"
        }
        if ((Get-Date) -gt $deadline) { try { Stop-Process -Id $p.Id -Force } catch {}; throw "fixture port not ready" }
        Start-Sleep -Milliseconds 40
    }
    $port = [int](Get-Content -LiteralPath $portFile -Raw).Trim()
    $srv = [pscustomobject]@{ Process = $p; Port = $port; BaseUrl = "http://127.0.0.1:$port" }
    [void]$script:ActiveServers.Add($srv)
    return $srv
}

function Get-QaLog {
    param($Server)
    $raw = Invoke-RestMethod -Uri "$($Server.BaseUrl)/__log" -TimeoutSec 10
    return @($raw)
}

function Stop-QaServer {
    param($Server)
    if ($null -eq $Server) { return }
    try {
        if (-not $Server.Process.HasExited) {
            Stop-Process -Id $Server.Process.Id -Force -ErrorAction Stop
            [void]$Server.Process.WaitForExit(5000)
        }
    } catch {}
}

function ConvertTo-QaLocalScript {
    param([string]$Text, [string]$BaseUrl)
    $map = [ordered]@{
        GITEE_RAW_BASE = "$BaseUrl/gitee/raw"
        GITEE_RELEASE_BASE = "$BaseUrl/gitee/releases/download"
        GITEE_API_TAGS_BASE = "$BaseUrl/api/gitee/releases/tags"
        GITHUB_RAW_BASE = "$BaseUrl/github/raw"
        GITHUB_RELEASE_BASE = "$BaseUrl/github/releases/download"
        GITHUB_API_TAGS_BASE = "$BaseUrl/api/github/releases/tags"
        GITHUB_API_LATEST = "$BaseUrl/api/github/releases/latest"
        GITHUB_API_CONTENTS = "$BaseUrl/api/github/contents"
    }
    $result = $Text
    foreach ($key in $map.Keys) {
        $pattern = '(?m)^(\$' + [regex]::Escape($key) + '\s*=\s*)"[^"]+"'
        $result = [regex]::Replace($result, $pattern, ('$1"' + $map[$key] + '"'))
    }
    return $result
}

function Save-QaText {
    param([string]$Path, [string]$Text)
    [IO.File]::WriteAllText($Path, $Text, $script:Utf8NoBom)
    return $Path
}

function Get-QaLocalInstallPath {
    param($Server)
    $text = [IO.File]::ReadAllText($script:InstallSource, [Text.Encoding]::UTF8)
    $local = ConvertTo-QaLocalScript $text $Server.BaseUrl
    return Save-QaText (Join-Path $script:CurrentCase "install.local.ps1") $local
}

function Get-QaLocalUpgradePath {
    param($Server)
    $text = [IO.File]::ReadAllText($script:UpgradeSource, [Text.Encoding]::UTF8)
    $local = ConvertTo-QaLocalScript $text $Server.BaseUrl
    return Save-QaText (Join-Path $script:CurrentCase "upgrade.local.ps1") $local
}

function Get-QaServedInstallTemplate {
    $text = [IO.File]::ReadAllText($script:InstallSource, [Text.Encoding]::UTF8)
    return ConvertTo-QaLocalScript $text "{BASE}"
}

function Get-QaServedUpgradeTemplate {
    $text = [IO.File]::ReadAllText($script:UpgradeSource, [Text.Encoding]::UTF8)
    return ConvertTo-QaLocalScript $text "{BASE}"
}

function Invoke-QaChild {
    param([string]$ScriptPath, [string]$TargetDir, [hashtable]$ExtraEnv = @{}, [switch]$BlockExtractDir)
    $runDir = New-QaDir (Join-Path $script:CurrentCase ("run-" + [guid]::NewGuid().ToString("N")))
    $tempDir = New-QaDir (Join-Path $runDir "temp")
    if ($BlockExtractDir) {
        $blocked = New-QaDir (Join-Path $tempDir "CLFCode_extract")
        $script:QaHoldStream = [IO.File]::Open((Join-Path $blocked "hold.txt"), [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    }
    $wrapper = Join-Path $runDir "invoke.ps1"
    $escaped = $ScriptPath.Replace("'", "''")
    $wrapperText = "`$ErrorActionPreference = 'Stop'`r`nInvoke-Expression ([IO.File]::ReadAllText('$escaped', [Text.Encoding]::UTF8))`r`n"
    [IO.File]::WriteAllText($wrapper, $wrapperText, [Text.UTF8Encoding]::new($true))
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $script:Engine
    $psi.Arguments = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$wrapper`""
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.EnvironmentVariables["CLFCODE_TEST_INSTALL_DIR"] = $TargetDir
    $psi.EnvironmentVariables["CLFCODE_TEST_SKIP_PATH"] = "1"
    $psi.EnvironmentVariables["TEMP"] = $tempDir
    $psi.EnvironmentVariables["TMP"] = $tempDir
    $psi.EnvironmentVariables["CLFQA_SECRET_SENTINEL"] = "do-not-print-9f3a1c"
    if ($psi.EnvironmentVariables.ContainsKey("CLFCODE_TEST_INSTALL_URL")) { $psi.EnvironmentVariables.Remove("CLFCODE_TEST_INSTALL_URL") }
    foreach ($key in $ExtraEnv.Keys) { $psi.EnvironmentVariables[$key] = [string]$ExtraEnv[$key] }
    $p = New-Object Diagnostics.Process
    $p.StartInfo = $psi
    $watch = [Diagnostics.Stopwatch]::StartNew()
    [void]$p.Start()
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    $finished = $p.WaitForExit(70000)
    if (-not $finished) {
        try { $p.Kill() } catch {}
        throw "child timeout: $ScriptPath"
    }
    $p.WaitForExit()
    $stdout = $outTask.Result
    $stderr = $errTask.Result
    $ansi = [regex]::Escape([string][char]27) + '\[[0-9;?]*[A-Za-z]'
    $all = (($stdout + "`n" + $stderr) -replace $ansi, "")
    $watch.Stop()
    return [pscustomobject]@{ ExitCode = $p.ExitCode; StdOut = $stdout; StdErr = $stderr; Output = $all; TempDir = $tempDir; ElapsedSeconds = $watch.Elapsed.TotalSeconds }
}

function Set-QaRoutes {
    param([hashtable]$Routes, [string]$Path, [hashtable]$Spec)
    $Routes[$Path] = $Spec
}

function New-QaApiBody {
    param([string]$Name, [string]$AssetPath = $null, [string]$ExtraName = $null, [string]$ExtraPath = $null)
    $assets = @()
    if ($Name) { $assets += @{ name = $Name; browser_download_url = "{BASE}$AssetPath" } }
    if ($ExtraName) { $assets += @{ name = $ExtraName; browser_download_url = "{BASE}$ExtraPath" } }
    return (@{ assets = @($assets) } | ConvertTo-Json -Depth 8 -Compress)
}

function New-QaReleaseBody {
    param([string]$Tag)
    return (@{ tag_name = $Tag } | ConvertTo-Json -Compress)
}

function New-QaGitHubContentsSpec {
    param([string]$Template)
    return @{ status = 200; github_contents = $Template }
}

function New-QaZip {
    param([string]$Path, [string]$Version, [switch]$OmitExe, [switch]$OmitVersion, [string]$ManifestVersion = $null, [string]$LayoutVersion = $null, [string]$ConfigJson = '{"fixture":true}')
    if (-not $ManifestVersion) { $ManifestVersion = $Version }
    if (-not $LayoutVersion) { $LayoutVersion = $Version }
    $root = Join-Path $script:CurrentCase ("zipsrc-" + [guid]::NewGuid().ToString("N"))
    $top = Join-Path $root "CLFCode-$LayoutVersion"
    $rel = New-QaDir (Join-Path $top "bin\Release")
    [void](New-QaDir (Join-Path $top "config"))
    [void](New-QaDir (Join-Path $top "doc"))
    if (-not $OmitExe) { [IO.File]::WriteAllText((Join-Path $rel "CLFCode.exe"), "new-exe-$Version", $script:Utf8NoBom) }
    if (-not $OmitVersion) { [IO.File]::WriteAllText((Join-Path $top "VERSION"), "$ManifestVersion`n", $script:Utf8NoBom) }
    [IO.File]::WriteAllText((Join-Path $top "README.txt"), "fixture $Version", $script:Utf8NoBom)
    [IO.File]::WriteAllText((Join-Path $top "config\agent_settings.json"), $ConfigJson, $script:Utf8NoBom)
    [IO.File]::WriteAllText((Join-Path $top "doc\README.md"), "fixture doc $Version", $script:Utf8NoBom)
    Compress-Archive -Path $top -DestinationPath $Path -Force
    return $Path
}

function New-QaSentinelInstall {
    param([string]$Dir, [string]$Version)
    $exeDir = New-QaDir (Join-Path $Dir "bin\Release")
    $cfgDir = New-QaDir (Join-Path $Dir "config")
    [IO.File]::WriteAllText((Join-Path $exeDir "CLFCode.exe"), "old-exe-$Version", $script:Utf8NoBom)
    [IO.File]::WriteAllText((Join-Path $Dir "VERSION"), "$Version`n", $script:Utf8NoBom)
    [IO.File]::WriteAllText((Join-Path $cfgDir "agent_settings.local.json"), "old-secret-settings-$Version", $script:Utf8NoBom)
    $sentinels = @("doc\contextHistory\session.sentinel", "doc\log\clf_agent.sentinel", "doc\debug\crash.sentinel")
    for ($i = 0; $i -lt $sentinels.Count; $i++) {
        $p = Join-Path $Dir $sentinels[$i]
        [void](New-QaDir (Split-Path -Parent $p))
        [IO.File]::WriteAllText($p, "preserve-me-$i-$Version", $script:Utf8NoBom)
    }
}

function New-QaBackslashZip {
    param([string]$Path, [string]$Version)
    $fs = [IO.File]::Open($Path, [IO.FileMode]::CreateNew, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    $archive = [IO.Compression.ZipArchive]::new($fs, [IO.Compression.ZipArchiveMode]::Create, $false)
    try {
        $items = [ordered]@{
            "CLFCode-$Version\bin\Release\CLFCode.exe" = "new-exe-$Version"
            "CLFCode-$Version\VERSION" = "$Version`n"
            "CLFCode-$Version\config\agent_settings.json" = '{"fixture":true}'
            "CLFCode-$Version\README.txt" = "backslash-entry fixture $Version"
        }
        foreach ($name in $items.Keys) {
            $entry = $archive.CreateEntry($name)
            $stream = $entry.Open()
            try {
                $bytes = $script:Utf8NoBom.GetBytes([string]$items[$name])
                $stream.Write($bytes, 0, $bytes.Length)
            } finally { $stream.Dispose() }
        }
    } finally {
        $archive.Dispose()
        $fs.Dispose()
    }
    return $Path
}

function Get-QaTempFiles {
    param([string]$Dir)
    if (-not (Test-Path -LiteralPath $Dir)) { return @() }
    return @(Get-ChildItem -LiteralPath $Dir -Force | Where-Object { -not $_.PSIsContainer } | ForEach-Object Name)
}

function Get-QaTreeHash {
    param([string]$Dir)
    $lines = @()
    if (Test-Path -LiteralPath $Dir) {
        foreach ($f in (Get-ChildItem -LiteralPath $Dir -Recurse -File -Force | Sort-Object FullName)) {
            $rel = $f.FullName.Substring($Dir.Length).TrimStart('\')
            $lines += ($rel + "=" + (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash)
        }
    }
    return ($lines -join "`n")
}

function ConvertFrom-QaJsonText {
    param([string]$Text)
    if ((Get-Command ConvertFrom-Json).Parameters.ContainsKey("DateKind")) {
        return ($Text | ConvertFrom-Json -DateKind String)
    }
    return ($Text | ConvertFrom-Json)
}

function Read-QaConfig {
    param([string]$Path)
    return ConvertFrom-QaJsonText ([IO.File]::ReadAllText($Path, $script:Utf8Strict))
}

function New-QaConfigInstall {
    param([string]$Dir, [string]$Version, [string]$DefaultConfigJson, [string]$LocalConfigJson = $null)
    $exeDir = New-QaDir (Join-Path $Dir "bin\Release")
    $cfgDir = New-QaDir (Join-Path $Dir "config")
    [void](New-QaDir (Join-Path $Dir "doc\contextHistory"))
    [IO.File]::WriteAllText((Join-Path $exeDir "CLFCode.exe"), "old-exe-$Version", $script:Utf8NoBom)
    [IO.File]::WriteAllText((Join-Path $Dir "VERSION"), "$Version`n", $script:Utf8NoBom)
    [IO.File]::WriteAllText((Join-Path $cfgDir "agent_settings.json"), $DefaultConfigJson, $script:Utf8NoBom)
    if ($PSBoundParameters.ContainsKey("LocalConfigJson") -and $null -ne $LocalConfigJson) {
        [IO.File]::WriteAllText((Join-Path $cfgDir "agent_settings.local.json"), $LocalConfigJson, $script:Utf8NoBom)
    }
    [IO.File]::WriteAllText((Join-Path $Dir "doc\contextHistory\session.sentinel"), "preserve-history-$Version", $script:Utf8NoBom)
}

function Get-QaNestedValue {
    param($Object, [string[]]$Names)
    $current = $Object
    foreach ($name in $Names) { $current = $current.PSObject.Properties[$name].Value }
    return $current
}

function Test-QaHasProperty {
    param($Object, [string]$Name)
    return [bool](@($Object.PSObject.Properties | Where-Object { $_.Name -ceq $Name }).Count -eq 1)
}

$script:Tests = New-Object System.Collections.ArrayList

[void]$script:Tests.Add(@{ Id = "ST-01"; Run = {
    foreach ($file in @($script:InstallSource, $script:UpgradeSource)) {
        $bytes = [IO.File]::ReadAllBytes($file)
        Assert-True (-not ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF)) "$file must not have UTF-8 BOM"
        Assert-True (-not ($bytes -contains 13)) "$file must use LF only"
        $text = [IO.File]::ReadAllText($file, [Text.Encoding]::UTF8)
        $tokens = $null; $errors = $null
        $ast = [Management.Automation.Language.Parser]::ParseInput($text, [ref]$tokens, [ref]$errors)
        Assert-Equal $errors.Count 0 "$file must parse in $($script:EngineName)"
        Assert-True ($null -eq $ast.ParamBlock) "$file must not declare a top-level param() block"
    }
}})

[void]$script:Tests.Add(@{ Id = "ST-02"; Run = {
    $install = [IO.File]::ReadAllText($script:InstallSource, [Text.Encoding]::UTF8)
    $upgrade = [IO.File]::ReadAllText($script:UpgradeSource, [Text.Encoding]::UTF8)
    foreach ($pair in @(
        @("GITEE_RAW_BASE", 'https://gitee.com/$REPO_OWNER/$REPO_NAME/raw/master'),
        @("GITEE_RELEASE_BASE", 'https://gitee.com/$REPO_OWNER/$REPO_NAME/releases/download'),
        @("GITEE_API_TAGS_BASE", 'https://gitee.com/api/v5/repos/$REPO_OWNER/$REPO_NAME/releases/tags'),
        @("GITHUB_RAW_BASE", 'https://raw.githubusercontent.com/$GITHUB_OWNER/$REPO_NAME/master'),
        @("GITHUB_RELEASE_BASE", 'https://github.com/$GITHUB_OWNER/$REPO_NAME/releases/download'),
        @("GITHUB_API_TAGS_BASE", 'https://api.github.com/repos/$GITHUB_OWNER/$REPO_NAME/releases/tags'),
        @("GITHUB_API_LATEST", 'https://api.github.com/repos/$GITHUB_OWNER/$REPO_NAME/releases/latest')
    )) {
        $pattern = '(?m)^\$' + $pair[0] + '\s*=\s*"' + [regex]::Escape($pair[1]) + '"'
        Assert-Match $install $pattern "install.ps1 must define $($pair[0])"
    }
    Assert-Match $install '\$GITHUB_OWNER\s*=\s*"wjhwhs888"' "GitHub mirror owner"
    Assert-Match $install '\$REPO_OWNER\s*=\s*"sherlock0923"' "Gitee owner"
    Assert-NotMatch $install 'gitee\.com/api/[^\r\n]*releases/latest' "Gitee release API must not use releases/latest"
    Assert-Match $install '\$versionInfo = Get-ClfRemoteVersion' "installer routes version lookup through source resolver"
    Assert-Match $upgrade '\$GITHUB_API_CONTENTS\s*=\s*"https://api\.github\.com/repos/\$GITHUB_OWNER/\$REPO_NAME/contents"' "upgrade GitHub contents API constant"
    Assert-NotMatch $upgrade 'releases/latest' "upgrade shell does not query a version endpoint"
    Assert-NotMatch ($install + $upgrade) 'access_token=' "installer fallback must stay anonymous"
    Assert-Match $upgrade '(?m)^\$GITEE_RAW_BASE\s*=\s*"https://gitee\.com/\$REPO_OWNER/\$REPO_NAME/raw/master"' "upgrade Gitee raw constant"
    Assert-Match $upgrade '(?m)^\$GITHUB_RAW_BASE\s*=\s*"https://raw\.githubusercontent\.com/\$GITHUB_OWNER/\$REPO_NAME/master"' "upgrade GitHub raw constant"
}})

[void]$script:Tests.Add(@{ Id = "ST-03"; Run = {
    $readme = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "README.md"), [Text.Encoding]::UTF8)
    $release = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "release.ps1"), [Text.Encoding]::UTF8)
    $giteeInstall = "irm https://gitee.com/sherlock0923/CLFCode/raw/master/install.ps1 | iex"
    $giteeUpgrade = "irm https://gitee.com/sherlock0923/CLFCode/raw/master/upgrade.ps1 | iex"
    $githubInstall = "irm https://raw.githubusercontent.com/wjhwhs888/CLFCode/master/install.ps1 | iex"
    $githubUpgrade = "irm https://raw.githubusercontent.com/wjhwhs888/CLFCode/master/upgrade.ps1 | iex"
    foreach ($s in @($giteeInstall, $giteeUpgrade, $githubInstall, $githubUpgrade)) {
        Assert-True ($readme.Contains($s)) "README must contain: $s"
    }
    foreach ($s in @($giteeInstall, $giteeUpgrade, $githubInstall, $githubUpgrade)) {
        Assert-True ($release.Contains($s)) "release.ps1 generated README must contain: $s"
    }
}})

[void]$script:Tests.Add(@{ Id = "ST-04"; Run = {
    $release = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "release.ps1"), [Text.Encoding]::UTF8)
    $tokens = $null; $errors = $null
    [void][Management.Automation.Language.Parser]::ParseInput($release, [ref]$tokens, [ref]$errors)
    Assert-Equal $errors.Count 0 "release.ps1 must parse in $($script:EngineName)"
    Assert-Match $release 'Compress-Archive -Path \$ReleaseDir' "release packaging unchanged"
    Assert-Match $release 'Uploading to Gitee' "Gitee upload remains"
    Assert-Match $release 'Uploading to GitHub' "GitHub upload remains"
}})

[void]$script:Tests.Add(@{ Id = "IN-01"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $scriptPath = Get-QaLocalInstallPath $srv
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild $scriptPath $target
        Assert-Equal $r.ExitCode 0 "healthy Gitee install exits 0"
        Assert-Match $r.Output 'Gitee' "output names Gitee source"
        Assert-NotMatch $r.Output 'do-not-print-9f3a1c' "child output must not leak environment"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "installed VERSION"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "installed exe fixture"
        Assert-True (Test-Path -LiteralPath (Join-Path $target "uninstall.ps1")) "uninstall script generated"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") ("/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip") "only Gitee version then direct asset"
        Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "child temp cleaned after install"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-02"; Run = {
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $srv = Start-QaServer $routes
    try {
        $scriptPath = Get-QaLocalInstallPath $srv
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaDir (Join-Path $target "bin\Release"))
        [IO.File]::WriteAllText((Join-Path $target "bin\Release\CLFCode.exe"), "already-here", $script:Utf8NoBom)
        [IO.File]::WriteAllText((Join-Path $target "VERSION"), "v9.9.9`n", $script:Utf8NoBom)
        $before = Get-QaTreeHash $target
        $r = Invoke-QaChild $scriptPath $target
        Assert-Equal $r.ExitCode 0 "already latest exits 0"
        Assert-Match $r.Output 'GitHub' "already-latest guidance includes GitHub"
        Assert-Match $r.Output '/github/raw/upgrade\.ps1' "already-latest prints fallback upgrade command"
        Assert-Equal ((@((Get-QaLog $srv) | ForEach-Object { $_.path })) -join ",") "/gitee/raw/VERSION" "already latest only queries Gitee version"
        Assert-Equal (Get-QaTreeHash $target) $before "already latest does not touch target"
        Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "already latest leaves no temp file"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-03"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $variant = 0
    foreach ($badVersion in @("", "not-a-version", "<html>login required</html>", "v9.9.9`nv9.9.8")) {
        $variant++
        $routes = @{}
        $routes["/gitee/raw/VERSION"] = @{ status = 200; body = $badVersion }
        $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.9.9") }
        $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
        $srv = Start-QaServer $routes
        try {
            $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) (Join-Path $script:CurrentCase "target-$variant")
            Assert-Equal $r.ExitCode 0 "invalid Gitee VERSION variant $variant falls back and installs"
            Assert-Match $r.Output 'Gitee' "warning identifies Gitee variant $variant"
            Assert-Match $r.Output 'GitHub' "warning identifies GitHub variant $variant"
            $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
            Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/api/github/releases/latest,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "fallback request order variant $variant"
            Assert-Equal ((Get-Content -LiteralPath (Join-Path $script:CurrentCase "target-$variant\VERSION") -Raw).Trim()) "v9.9.9" "fallback installed version variant $variant"
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "IN-04"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    foreach ($mode in @("forbidden", "timeout")) {
        $routes = @{}
        if ($mode -eq "forbidden") {
            $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Access denied" }
        } else {
            $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n"; delay = 12 }
        }
        $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.9.9") }
        $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
        $srv = Start-QaServer $routes
        try {
            $target = Join-Path $script:CurrentCase "target-$mode"
            $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
            Assert-Equal $r.ExitCode 0 "version $mode falls back to GitHub"
            Assert-Match $r.Output 'Gitee' "Gitee mentioned for $mode"
            Assert-Match $r.Output 'GitHub' "GitHub mentioned for $mode"
            if ($mode -eq "timeout") {
                Assert-True ($r.ElapsedSeconds -ge 8 -and $r.ElapsedSeconds -lt 30) "10s version timeout bounded (elapsed $($r.ElapsedSeconds)s)"
            }
            Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "installed after $mode"
            $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
            Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/api/github/releases/latest,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "request order after $mode"
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "IN-05"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Access denied" }
    $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.9.9") }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "GitHub version source installs"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/api/github/releases/latest,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "source affinity: no Gitee asset retry after GitHub version"
        Assert-NotMatch ($paths -join "`n") '/api/github/releases/tags|/api/gitee/|/gitee/releases/' "no tag API or Gitee release request on direct GitHub success"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-06"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 404; body = "missing" }
    $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 200; body = (New-QaApiBody "CLFCode-v9.9.9-win64.zip" "/assets/gitee/from-api.zip") }
    $routes["/assets/gitee/from-api.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "Gitee API fallback installs"
        Assert-Match $r.Output 'Gitee' "reports Gitee source"
        Assert-Match $r.Output 'API' "reports API route"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/gitee/releases/tags/v9.9.9,/assets/gitee/from-api.zip" "Gitee direct then tag API only"
        Assert-NotMatch ($paths -join "`n") '/github/|/api/github/' "no GitHub request when Gitee API succeeds"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-07"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $newer = New-QaZip -Path (Join-Path $script:CurrentCase "newer.zip") -Version "v9.10.0"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 403; body = "denied" }
    $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 404; body = '{"message":"missing"}' }
    $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.10.0") }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $routes["/github/releases/download/v9.10.0/CLFCode-v9.10.0-win64.zip"] = @{ status = 200; file = $newer }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "Gitee metadata + GitHub same-version asset succeeds"
        Assert-Match $r.Output 'GitHub' "switch to GitHub reported"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "must install Gitee-selected version, not GitHub newer version"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "installed payload is selected version"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/gitee/releases/tags/v9.9.9,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "only same-version GitHub direct asset requested"
        Assert-NotMatch ($paths -join "`n") '/api/github/releases/latest|v9\.10\.0|/api/github/' "no GitHub metadata/newer asset request"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-08"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; body = "<!DOCTYPE html><html><body>Please sign in to Gitee. This is not a release archive.</body></html>" }
    $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 404; body = "missing" }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "HTTP 200 HTML asset is rejected and GitHub valid asset installs"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "installed payload is real fixture, not HTML"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/gitee/releases/tags/v9.9.9,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "HTML direct download counted as failure and next source used"
        Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "rejected package cleaned from temp"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-09"; Run = {
    $valid = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $bytes = [IO.File]::ReadAllBytes($valid)
    $truncated = Join-Path $script:CurrentCase "truncated.zip"
    [IO.File]::WriteAllBytes($truncated, [byte[]]$bytes[0..([int]($bytes.Length / 2))])
    $empty = Join-Path $script:CurrentCase "empty.zip"
    [IO.File]::WriteAllBytes($empty, [byte[]](0x50,0x4b,0x05,0x06,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0))
    $noExe = New-QaZip -Path (Join-Path $script:CurrentCase "noexe.zip") -Version "v9.9.9" -OmitExe
    $wrongManifest = New-QaZip -Path (Join-Path $script:CurrentCase "wrongmanifest.zip") -Version "v9.9.9" -ManifestVersion "v9.9.8"
    $wrongLayout = New-QaZip -Path (Join-Path $script:CurrentCase "wronglayout.zip") -Version "v9.9.9" -LayoutVersion "v9.9.8" -ManifestVersion "v9.9.8"
    $variants = @($truncated, $empty, $noExe, $wrongManifest, $wrongLayout)
    for ($i = 0; $i -lt $variants.Count; $i++) {
        $routes = @{}
        $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
        $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $variants[$i] }
        $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 404; body = "missing" }
        $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $valid }
        $srv = Start-QaServer $routes
        try {
            $target = Join-Path $script:CurrentCase "target-$i"
            $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
            Assert-Equal $r.ExitCode 0 "bad archive variant $i rejected, GitHub valid installs"
            Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "valid payload installed for bad archive variant $i"
            $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
            Assert-Equal $paths.Count 4 "bad archive variant $i continued through Gitee API to GitHub"
            Assert-Equal $paths[3] "/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "GitHub reached for bad archive variant $i"
            Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "bad archive variant $i leaves no temp zip"
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "IN-10"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $htmlAsset = Join-Path $script:CurrentCase "fake-api-asset.html"
    [IO.File]::WriteAllText($htmlAsset, "<html>not a release archive, returned by asset endpoint with HTTP 200</html>", $script:Utf8NoBom)
    foreach ($mode in @("wrong-name", "html-api-asset")) {
        $routes = @{}
        $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
        $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 404; body = "missing" }
        if ($mode -eq "wrong-name") {
            $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 200; body = (New-QaApiBody "CLFCode-v9.9.8-win64.zip" "/assets/gitee/wrong.zip") }
            $routes["/assets/gitee/wrong.zip"] = @{ status = 200; file = $zip }
        } else {
            $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 200; body = (New-QaApiBody "CLFCode-v9.9.9-win64.zip" "/assets/gitee/html.zip") }
            $routes["/assets/gitee/html.zip"] = @{ status = 200; file = $htmlAsset }
        }
        $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
        $srv = Start-QaServer $routes
        try {
            $target = Join-Path $script:CurrentCase "target-$mode"
            $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
            Assert-Equal $r.ExitCode 0 "$mode rejected then GitHub succeeds"
            Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "valid GitHub payload installed after $mode"
            $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
            if ($mode -eq "wrong-name") {
                Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/gitee/releases/tags/v9.9.9,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "wrong-name asset is not downloaded"
            } else {
                Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/gitee/releases/tags/v9.9.9,/assets/gitee/html.zip,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "HTML API asset is rejected before GitHub"
            }
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "IN-11"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Access denied" }
    $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.9.9") }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 500; body = "direct unavailable" }
    $routes["/api/github/releases/tags/v9.9.9"] = @{ status = 200; body = (New-QaApiBody "CLFCode-v9.9.9-win64.zip" "/assets/github/ok.zip") }
    $routes["/assets/github/ok.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "GitHub API fallback succeeds"
        Assert-Match $r.Output 'GitHub' "GitHub source reported"
        Assert-Match $r.Output 'API' "GitHub API route reported"
        $logs = @(Get-QaLog $srv)
        $paths = @($logs | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/api/github/releases/latest,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/github/releases/tags/v9.9.9,/assets/github/ok.zip" "GitHub direct then tag API only"
        Assert-NotMatch ($paths -join "`n") '/gitee/releases/|/api/gitee/' "no Gitee asset requests after GitHub version"
        $apiLog = @($logs | Where-Object { $_.path -eq "/api/github/releases/tags/v9.9.9" })[0]
        Assert-Equal ([string]$apiLog.headers.'User-Agent') "CLFCode-Installer" "GitHub API sends explicit User-Agent"
        Assert-Equal ([string]$apiLog.headers.Accept) "application/vnd.github+json" "GitHub API sends Accept header"
        $latestLog = @($logs | Where-Object { $_.path -eq "/api/github/releases/latest" })[0]
        Assert-Equal ([string]$latestLog.headers.'User-Agent') "CLFCode-Installer" "GitHub latest version API sends explicit User-Agent"
        Assert-Equal ([string]$latestLog.headers.Accept) "application/vnd.github+json" "GitHub latest version API sends Accept header"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-12"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Access denied" }
    $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.9.9") }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 500; body = "down" }
    $routes["/api/github/releases/tags/v9.9.9"] = @{ status = 404; body = "missing" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "reverse source fallback succeeds"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "selected GitHub-reported version installed from Gitee same version"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/api/github/releases/latest,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/github/releases/tags/v9.9.9,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "GitHub tried first after GitHub version, then Gitee"
        Assert-NotMatch ($paths -join "`n") '/api/gitee/' "Gitee direct success needs no API"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-13"; Run = {
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Gitee denied" }
    $routes["/api/github/releases/latest"] = @{ status = 500; body = '{"message":"GitHub unavailable"}' }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-True ($r.ExitCode -ne 0) "both version sources failing exits nonzero"
        Assert-Match $r.Output 'Gitee' "failure output names Gitee"
        Assert-Match $r.Output 'GitHub' "failure output names GitHub"
        Assert-NotMatch $r.Output 'do-not-print-9f3a1c' "failure does not leak environment"
        Assert-True (-not (Test-Path -LiteralPath $target)) "failed version lookup does not create target"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/api/github/releases/latest" "no asset/API requests when both versions fail"
        Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "no temp download after version failure"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-14"; Run = {
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 403; body = "denied" }
    $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 403; body = "rate limited" }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 500; body = "unavailable" }
    $routes["/api/github/releases/tags/v9.9.9"] = @{ status = 200; body = (New-QaApiBody "other-win64.zip" "/assets/github/wrong.zip") }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $before = Get-QaTreeHash $target
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-True ($r.ExitCode -ne 0) "all artifact candidates failing exits nonzero"
        Assert-Match $r.Output 'Gitee' "failure output names Gitee"
        Assert-Match $r.Output 'GitHub' "failure output names GitHub"
        Assert-NotMatch $r.Output 'do-not-print-9f3a1c' "artifact failure does not leak environment"
        Assert-Equal (Get-QaTreeHash $target) $before "all downloads failing leaves existing installation byte-identical"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/gitee/releases/tags/v9.9.9,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip,/api/github/releases/tags/v9.9.9" "all four artifact candidates attempted; wrong API asset not downloaded"
        Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "all failed artifact downloads cleaned from temp"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-15"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    $script:QaHoldStream = $null
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $before = Get-QaTreeHash $target
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target -BlockExtractDir
        Assert-True ($r.ExitCode -ne 0) "locked extract path makes installation fail"
        Assert-Equal (Get-QaTreeHash $target) $before "existing installer rolls back old tree after download validation passes"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "installation failure does not retry another source"
        $backup = @(Get-ChildItem -LiteralPath $r.TempDir -Directory -Filter "CLFCode_backup_*" -ErrorAction SilentlyContinue)
        Assert-True ($backup.Count -eq 1) "failed install preserves one rescue backup as existing behavior"
    } finally {
        if ($script:QaHoldStream) { $script:QaHoldStream.Dispose(); $script:QaHoldStream = $null }
        Stop-QaServer $srv
    }
}})

[void]$script:Tests.Add(@{ Id = "IN-16"; Run = {
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "denied" }
    $routes["/api/github/releases/latest"] = @{ status = 500; body = '{"message":"down"}' }
    $srv = Start-QaServer $routes
    try {
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) (Join-Path $script:CurrentCase "target")
        Assert-True ($r.ExitCode -ne 0) "failure case for secret check exits nonzero"
        Assert-NotMatch $r.Output 'do-not-print-9f3a1c' "sentinel secret absent from stdout/stderr"
        $port = $srv.Port
        Stop-QaServer $srv
        $closed = $false
        try {
            $client = New-Object Net.Sockets.TcpClient
            $iar = $client.BeginConnect("127.0.0.1", $port, $null, $null)
            [void]$iar.AsyncWaitHandle.WaitOne(500)
            if ($client.Connected) { $client.EndConnect($iar) }
            $closed = -not $client.Connected
            $client.Close()
        } catch { $closed = $true }
        Assert-True $closed "fixture listener stopped and port released"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "IN-17"; Run = {
    $zip = New-QaBackslashZip (Join-Path $script:CurrentCase "backslash-entries.zip") "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "backslash-entry ZIP (official package shape) installs on $($script:EngineName)"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "installed VERSION from backslash-entry ZIP"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "exe extracted at normalized path without garbled filename"
        Assert-True (Test-Path -LiteralPath (Join-Path $target "config\agent_settings.json")) "nested config extracted from backslash-entry ZIP"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "backslash ZIP uses normal Gitee request sequence"
        Assert-Equal (@(Get-QaTempFiles $r.TempDir).Count) 0 "backslash ZIP install leaves no temp files"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-01"; Run = {
    $target = Join-Path $script:CurrentCase "target"
    $upgrade = Get-QaLocalUpgradePath ([pscustomobject]@{ BaseUrl = "http://127.0.0.1:9" })
    $r = Invoke-QaChild $upgrade $target
    Assert-True ($r.ExitCode -ne 0) "upgrade refuses missing installed exe"
    Assert-Match $r.Output 'GitHub' "not-installed guidance includes GitHub fallback install"
    Assert-True (-not (Test-Path -LiteralPath $target)) "not-installed upgrade creates nothing"
    Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "not-installed upgrade makes no temp scripts"
}})

[void]$script:Tests.Add(@{ Id = "UP-02"; Run = {
    $routes = @{}
    $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = (Get-QaServedInstallTemplate) }
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.9")
        $before = Get-QaTreeHash $target
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
        Assert-Equal $r.ExitCode 0 "up-to-date upgrade exits 0"
        Assert-Match $r.Output 'Gitee' "inner installer reports Gitee version"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/gitee/raw/VERSION" "shell no longer does separate VERSION pre-query"
        Assert-Equal (Get-QaTreeHash $target) $before "up-to-date upgrade leaves installed tree unchanged"
        Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "downloaded or BOM script cleaned after success"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-03"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = (Get-QaServedInstallTemplate) }
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
        Assert-Equal $r.ExitCode 0 "healthy Gitee upgrade exits 0"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "upgraded VERSION"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "upgraded exe fixture"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "config\agent_settings.local.json"))) "old-secret-settings-v9.9.8" "local config preserved"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "doc\contextHistory\session.sentinel"))) "preserve-me-0-v9.9.8" "history preserved"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "doc\log\clf_agent.sentinel"))) "preserve-me-1-v9.9.8" "log preserved"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "doc\debug\crash.sentinel"))) "preserve-me-2-v9.9.8" "debug artifact preserved"
        Assert-True (Test-Path -LiteralPath (Join-Path $target "config\agent_settings.json")) "new package default config installed"
        $leftovers = @(Get-ChildItem -LiteralPath $script:CurrentCase -Force -Directory | Where-Object { $_.Name -like "target.old-*" })
        Assert-Equal $leftovers.Count 0 "old renamed directory removed after successful upgrade"
        Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "upgrade temp files and dirs cleaned"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "healthy upgrade request sequence"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-04"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/install.ps1"] = @{ status = 403; body = "Access denied" }
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Access denied" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 403; body = "Access denied" }
    $routes["/api/gitee/releases/tags/v9.9.9"] = @{ status = 403; body = "Access denied" }
    $routes["/api/github/contents/install.ps1"] = (New-QaGitHubContentsSpec (Get-QaServedInstallTemplate))
    $routes["/api/github/releases/latest"] = @{ status = 200; body = (New-QaReleaseBody "v9.9.9") }
    $routes["/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
        Assert-Equal $r.ExitCode 0 "complete Gitee outage: both wrapper and installer fall back to GitHub"
        Assert-Match $r.Output 'Gitee' "outage output mentions failed Gitee"
        Assert-Match $r.Output 'GitHub' "outage output reports GitHub fallback"
        Assert-NotMatch $r.Output 'do-not-print-9f3a1c' "outage output does not leak environment"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "outage fallback upgrades VERSION"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "bin\Release\CLFCode.exe"))) "new-exe-v9.9.9" "outage fallback installs new exe"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "config\agent_settings.local.json"))) "old-secret-settings-v9.9.8" "outage fallback preserves config"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "doc\contextHistory\session.sentinel"))) "preserve-me-0-v9.9.8" "outage fallback preserves history"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/api/github/contents/install.ps1,/gitee/raw/VERSION,/api/github/releases/latest,/github/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "full fallback exact request chain"
        $leftovers = @(Get-ChildItem -LiteralPath $script:CurrentCase -Force -Directory | Where-Object { $_.Name -like "target.old-*" })
        Assert-Equal $leftovers.Count 0 "outage fallback removes old dir after success"
        Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "outage fallback cleans temp scripts/package"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-05"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    foreach ($mode in @("html", "empty", "wrong-header")) {
        $routes = @{}
        if ($mode -eq "html") { $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = "<html><body>login / WAF interception page, not a script</body></html>" } }
        elseif ($mode -eq "empty") { $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = "" } }
        else { $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = "# not the CLFCode installer`nWrite-Output should-not-run" } }
        $routes["/api/github/contents/install.ps1"] = (New-QaGitHubContentsSpec (Get-QaServedInstallTemplate))
        $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
        $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
        $srv = Start-QaServer $routes
        try {
            $target = Join-Path $script:CurrentCase "target-$mode"
            [void](New-QaSentinelInstall $target "v9.9.8")
            $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
            Assert-Equal $r.ExitCode 0 "soft-invalid Gitee installer ($mode) falls back to GitHub"
            Assert-NotMatch $r.Output 'should-not-run' "invalid Gitee script was never executed ($mode)"
            Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "valid GitHub installer executed after $mode"
            $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
            Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/api/github/contents/install.ps1,/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "validation fallback request sequence for $mode"
            Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "invalid installer temp files cleaned ($mode)"
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "UP-06"; Run = {
    $routes = @{}
    $routes["/gitee/raw/install.ps1"] = @{ status = 403; body = "Gitee denied" }
    $routes["/api/github/contents/install.ps1"] = @{ status = 500; body = '{"message":"GitHub unavailable"}' }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $before = Get-QaTreeHash $target
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
        Assert-True ($r.ExitCode -ne 0) "both installer script sources failing exits nonzero"
        Assert-Match $r.Output 'Gitee' "installer-script failure names Gitee"
        Assert-Match $r.Output 'GitHub' "installer-script failure names GitHub"
        Assert-Equal (Get-QaTreeHash $target) $before "old installation untouched when no installer obtained"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/api/github/contents/install.ps1" "no inner VERSION or ZIP request when both scripts fail"
        Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "failed downloads and BOM temp cleaned"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-07"; Run = {
    $routes = @{}
    $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = (Get-QaServedInstallTemplate) }
    $routes["/gitee/raw/VERSION"] = @{ status = 403; body = "Gitee denied" }
    $routes["/api/github/releases/latest"] = @{ status = 500; body = '{"message":"GitHub unavailable"}' }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $before = Get-QaTreeHash $target
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
        Assert-True ($r.ExitCode -ne 0) "inner installer failure propagates through wrapper"
        Assert-Match $r.Output 'Gitee' "inner failure retained in output (Gitee)"
        Assert-Match $r.Output 'GitHub' "inner failure retained in output (GitHub)"
        Assert-Equal (Get-QaTreeHash $target) $before "inner download failure leaves old install untouched"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/gitee/raw/VERSION,/api/github/releases/latest" "inner failure after wrapper download has no asset request"
        Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "wrapper temp scripts cleaned on propagated failure"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-08"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $routes["/gitee/raw/install.ps1"] = @{ status = 500; body = "must not be requested with local test override" }
    $routes["/api/github/contents/install.ps1"] = @{ status = 500; body = "must not be requested with local test override" }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        [void](New-QaSentinelInstall $target "v9.9.8")
        $localInstall = Get-QaLocalInstallPath $srv
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target -ExtraEnv @{ CLFCODE_TEST_INSTALL_URL = $localInstall }
        Assert-Equal $r.ExitCode 0 "existing local installer override still upgrades"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "override executed modified local installer"
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal ($paths -join ",") "/gitee/raw/VERSION,/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip" "override bypasses remote installer downloads"
        Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "override success cleans all temp copies"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-09"; Run = {
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9"
    $entryText = Get-QaServedUpgradeTemplate
    $routes = @{}
    $routes["/mirror/gitee/upgrade.ps1"] = @{ status = 200; body = $entryText }
    $routes["/mirror/github/upgrade.ps1"] = @{ status = 200; body = $entryText }
    $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = (Get-QaServedInstallTemplate) }
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        foreach ($entry in @("gitee", "github")) {
            $entryFile = Join-Path $script:CurrentCase "entry-$entry.ps1"
            Invoke-WebRequest -Uri "$($srv.BaseUrl)/mirror/$entry/upgrade.ps1" -OutFile $entryFile -UseBasicParsing
            $target = Join-Path $script:CurrentCase "target-$entry"
            [void](New-QaSentinelInstall $target "v9.9.8")
            $r = Invoke-QaChild $entryFile $target
            Assert-Equal $r.ExitCode 0 "served $entry upgrade entry upgrades isolated install"
            Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "entry $entry ends at same new version"
        }
        $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
        Assert-Equal (@($paths | Where-Object { $_ -eq "/mirror/gitee/upgrade.ps1" }).Count) 1 "Gitee entry fetched once"
        Assert-Equal (@($paths | Where-Object { $_ -eq "/mirror/github/upgrade.ps1" }).Count) 1 "GitHub entry fetched once"
        Assert-Equal (@($paths | Where-Object { $_ -eq "/gitee/raw/install.ps1" }).Count) 2 "both identical wrapper texts fetch same installer path"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "UP-10"; Run = {
    $badUtf8 = [Convert]::ToBase64String([byte[]](0xFF, 0xFE, 0xFD))
    $badScript = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes("Write-Output should-not-run`n"))
    $variants = [ordered]@{
        "missing-content" = '{"encoding":"base64"}'
        "wrong-encoding" = '{"encoding":"utf-8","content":"IyBub3QgZXhlY3V0ZWQ="}'
        "invalid-base64" = '{"encoding":"base64","content":"***not-base64***"}'
        "invalid-utf8" = ('{"encoding":"base64","content":"' + $badUtf8 + '"}')
        "not-installer-script" = ('{"encoding":"base64","content":"' + $badScript + '"}')
        "html-200" = '<html><body>GitHub interception page, not JSON</body></html>'
    }
    foreach ($mode in $variants.Keys) {
        $routes = @{}
        $routes["/gitee/raw/install.ps1"] = @{ status = 403; body = "Gitee denied" }
        $routes["/api/github/contents/install.ps1"] = @{ status = 200; body = $variants[$mode] }
        $srv = Start-QaServer $routes
        try {
            $target = Join-Path $script:CurrentCase "target-$mode"
            [void](New-QaSentinelInstall $target "v9.9.8")
            $before = Get-QaTreeHash $target
            $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
            Assert-True ($r.ExitCode -ne 0) "malformed GitHub contents ($mode) fails wrapper"
            Assert-NotMatch $r.Output 'should-not-run' "malformed GitHub contents never executed ($mode)"
            Assert-Equal (Get-QaTreeHash $target) $before "malformed GitHub contents leaves old install untouched ($mode)"
            $paths = @((Get-QaLog $srv) | ForEach-Object { $_.path })
            Assert-Equal ($paths -join ",") "/gitee/raw/install.ps1,/api/github/contents/install.ps1" "malformed contents stops before any installer execution ($mode)"
            Assert-Equal (@(Get-ChildItem -LiteralPath $r.TempDir -Force).Count) 0 "malformed contents leaves no temp script/BOM ($mode)"
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "CFG-01"; Run = {
    $templateJson = "{`n  `"agent`": {`n    `"image_input`": false,`n    `"vision_models`": [`"deepseek-flash`"]`n  },`n  `"computer_use`": { `"enabled`": false }`n}`n"
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "fresh install with new config template succeeds"
        $cfgPath = Join-Path $target "config\agent_settings.json"
        Assert-Equal ([IO.File]::ReadAllText($cfgPath, $script:Utf8Strict)) $templateJson "fresh install keeps packaged template bytes, no spurious rewrite"
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $target "config\agent_settings.local.json"))) "fresh install never creates local config"
        $cfg = Read-QaConfig $cfgPath
        Assert-True (Test-QaHasProperty $cfg.agent "image_input") "packaged new field present"
        Assert-Equal $cfg.agent.image_input $false "packaged image_input default preserved"
        Assert-Equal $cfg.computer_use.enabled $false "packaged computer_use default preserved"
        Assert-Equal (@(Get-ChildItem -LiteralPath (Join-Path $target "config") -Force | Where-Object { $_.Name -like "*.clfmigrate-*" }).Count) 0 "fresh install leaves no migration temp files"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-02"; Run = {
    $newText = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "config\agent_settings.json"), $script:Utf8Strict)
    $oldObj = ConvertFrom-QaJsonText $newText
    foreach ($field in @("image_input", "vision_models", "image_history_rounds")) { [void]$oldObj.agent.PSObject.Properties.Remove($field) }
    [void]$oldObj.PSObject.Properties.Remove("computer_use")
    $oldObj.connection.api_key = "qa-fake-old-key-cfg02"
    $oldObj.agent.security_mode = "edit"
    $oldObj.chat_completions.model = "custom-model-cfg02"
    $oldObj.agent | Add-Member -MemberType NoteProperty -Name "my_custom_plugin" -Value "keep-me"
    $oldText = $oldObj | ConvertTo-Json -Depth 100
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $newText
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v0.10.1" -DefaultConfigJson $oldText
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "old v0.10.1-shaped config upgrades successfully"
        $cfg = Read-QaConfig (Join-Path $target "config\agent_settings.json")
        Assert-Equal $cfg.agent.image_input $false "missing image_input filled with shipped false"
        Assert-Equal $cfg.agent.vision_models.Count 1 "vision_models array added"
        Assert-Equal $cfg.agent.vision_models[0] "deepseek-flash" "vision_models default list from template"
        Assert-Equal $cfg.agent.image_history_rounds 3 "image_history_rounds filled with 3"
        Assert-True (Test-QaHasProperty $cfg "computer_use") "new top-level computer_use section added"
        Assert-Equal $cfg.computer_use.enabled $false "CUA default remains disabled"
        Assert-Equal $cfg.connection.api_key "qa-fake-old-key-cfg02" "existing fake API key preserved"
        Assert-Equal $cfg.agent.security_mode "edit" "existing customized security_mode not reset"
        Assert-Equal $cfg.chat_completions.model "custom-model-cfg02" "existing customized model preserved"
        Assert-Equal $cfg.agent.my_custom_plugin "keep-me" "existing custom field preserved in default"
        Assert-Equal $cfg.connection.base_url "https://api.deepseek.com" "untouched old base_url remains"
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $target "config\agent_settings.local.json"))) "upgrade without local does not create one"
        Assert-NotMatch $r.Output 'qa-fake-old-key-cfg02' "migration output never prints existing API key"
        Assert-Equal (@(Get-ChildItem -LiteralPath (Join-Path $target "config") -Force | Where-Object { $_.Name -like "*.clfmigrate-*" }).Count) 0 "successful migration leaves no temp file"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-03"; Run = {
    $templateJson = @'
{
  "connection": {"base_url": "https://default.invalid", "api_key": ""},
  "agent": {
    "existing": {"old_child": "default", "new_child": {"zero": 0, "nothing": null, "off": false}},
    "new_bool": false,
    "new_list": ["a", "b"],
    "new_null": null,
    "new_obj": {"nested": {"flag": true}, "empty": {}, "items": [1, {"k": "v"}]},
    "added_zero": 0,
    "added_empty": "",
    "added_array": ["x", "y"]
  },
  "computer_use": {"enabled": false},
  "future_section": {"k": null}
}
'@
    $oldText = @'
{
  "connection": {"base_url": "https://mine.invalid", "api_key": "qa-fake-secret-key-cfg03"},
  "agent": {
    "existing": {"old_child": "mine", "custom_deep": [{"keep": "yes", "nums": [1, 2, 3]}]},
    "new_list": [],
    "new_obj": {"custom_sibling": "mine"},
    "new_null": "user-nonnull-value",
    "custom_top": {"z": true}
  },
  "user_root": {"keep": [true, null, {"x": "y"}]}
}
'@
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldText
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "recursive synthetic migration succeeds"
        $cfg = Read-QaConfig (Join-Path $target "config\agent_settings.json")
        Assert-Equal $cfg.connection.base_url "https://mine.invalid" "existing nested base_url preserved despite different template"
        Assert-True (Test-QaHasProperty $cfg.connection "api_key") "existing nested scalar api_key still present"
        Assert-Equal $cfg.connection.api_key "qa-fake-secret-key-cfg03" "existing nested fake API key preserved, not replaced by template empty string"
        Assert-Equal $cfg.agent.existing.old_child "mine" "existing child value not overwritten"
        Assert-Equal $cfg.agent.existing.new_child.zero 0 "new nested object zero added"
        Assert-True (Test-QaHasProperty $cfg.agent.existing.new_child "nothing") "new nested null property added and present"
        Assert-Equal $cfg.agent.existing.new_child.off $false "new nested false added"
        Assert-Equal $cfg.agent.existing.custom_deep.Count 1 "custom deep array preserved"
        Assert-Equal $cfg.agent.existing.custom_deep[0].keep "yes" "custom deep object value preserved"
        Assert-Equal (($cfg.agent.existing.custom_deep[0].nums) -join ",") "1,2,3" "custom numeric array content unchanged"
        Assert-Equal $cfg.agent.new_bool $false "missing false value added"
        Assert-True (Test-QaHasProperty $cfg.agent "new_null") "missing null property added"
        Assert-Equal $cfg.agent.new_null "user-nonnull-value" "existing user value at null-default path kept"
        Assert-Equal $cfg.agent.new_list.Count 0 "existing empty array not filled with template elements"
        Assert-Equal $cfg.agent.added_zero 0 "missing zero leaf added"
        Assert-True (Test-QaHasProperty $cfg.agent "added_empty") "missing empty string property added"
        Assert-Equal $cfg.agent.added_empty "" "empty string default exact"
        Assert-Equal $cfg.agent.added_array.Count 2 "missing array added"
        Assert-Equal ($cfg.agent.added_array -join ",") "x,y" "added array order exact"
        Assert-Equal $cfg.agent.new_obj.custom_sibling "mine" "existing object custom property preserved"
        Assert-Equal $cfg.agent.new_obj.nested.flag $true "missing nested flag inside existing object added"
        Assert-Equal (@($cfg.agent.new_obj.empty.PSObject.Properties).Count) 0 "missing empty object added"
        Assert-Equal $cfg.agent.new_obj.items.Count 2 "missing mixed array inside existing object added"
        Assert-Equal $cfg.agent.new_obj.items[1].k "v" "object inside added array preserved"
        Assert-Equal $cfg.agent.custom_top.z $true "custom nested object preserved"
        Assert-Equal $cfg.computer_use.enabled $false "missing whole computer_use subtree added"
        Assert-True (Test-QaHasProperty $cfg.future_section "k") "future top-level new object added"
        Assert-Equal $cfg.user_root.keep.Count 3 "top-level custom mixed array preserved"
        Assert-Equal $cfg.user_root.keep[2].x "y" "custom object inside array preserved"
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $target "config\agent_settings.local.json"))) "no local created in recursive case"
        Assert-NotMatch $r.Output 'qa-fake-secret-key-cfg03' "recursive migration output does not leak secret"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-04"; Run = {
    $templateJson = @'
{
  "connection": {"base_url": "https://template.invalid", "timeout": 30},
  "agent": {
    "image_input": false,
    "vision_models": ["deepseek-flash"],
    "image_history_rounds": 3,
    "security_mode": "auto",
    "scalar_to_obj": {"new": 1},
    "array_to_obj": {"x": 1},
    "object_to_scalar": {"a": 1}
  },
  "computer_use": {"enabled": false, "new_child": "default"},
  "logging": {"level": "info"}
}
'@
    $oldText = @'
{
  "connection": {"base_url": "https://custom.invalid", "timeout": 0, "custom": "keep", "api_key": "qa-fake-secret-key-cfg04"},
  "agent": {
    "image_input": true,
    "vision_models": ["my-private-vl"],
    "security_mode": "manual",
    "image_history_rounds": 0,
    "scalar_to_obj": "mine",
    "array_to_obj": ["a", "b"],
    "object_to_scalar": {"user": true},
    "custom_flag": false
  },
  "computer_use": {"enabled": true, "allowFoo": true},
  "logging": {"level": "debug"},
  "custom_top": {"n": null}
}
'@
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldText
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "existing-value/type-conflict migration still exits 0"
        $cfg = Read-QaConfig (Join-Path $target "config\agent_settings.json")
        Assert-Equal $cfg.agent.image_input $true "existing true not overwritten by template false"
        Assert-Equal $cfg.agent.vision_models.Count 1 "existing custom vision list length kept"
        Assert-Equal $cfg.agent.vision_models[0] "my-private-vl" "existing custom vision list value kept"
        Assert-Equal $cfg.agent.security_mode "manual" "existing security_mode kept"
        Assert-Equal $cfg.agent.image_history_rounds 0 "existing zero not overwritten by template 3"
        Assert-Equal $cfg.computer_use.enabled $true "existing CUA true not disabled by template false"
        Assert-Equal $cfg.computer_use.allowFoo $true "existing CUA custom child kept"
        Assert-Equal $cfg.computer_use.new_child "default" "sibling missing inside existing object still added"
        Assert-Equal $cfg.agent.custom_flag $false "existing false custom flag kept"
        Assert-True ($cfg.agent.scalar_to_obj -is [string]) "scalar not converted to template object"
        Assert-Equal $cfg.agent.scalar_to_obj "mine" "scalar conflict value exact"
        Assert-Equal $cfg.agent.array_to_obj.Count 2 "array conflict not converted to object"
        Assert-Equal ($cfg.agent.array_to_obj -join ",") "a,b" "array conflict content exact"
        Assert-Equal $cfg.agent.object_to_scalar.user $true "existing object value at scalar-template path kept"
        Assert-Equal $cfg.agent.object_to_scalar.a 1 "missing child added when both sides are objects"
        Assert-Equal $cfg.logging.level "debug" "existing debug logging kept vs template info"
        Assert-Equal $cfg.connection.timeout 0 "existing numeric zero kept"
        Assert-Equal $cfg.connection.custom "keep" "existing connection custom field kept"
        Assert-True (Test-QaHasProperty $cfg.custom_top "n") "top-level custom null property retained"
        Assert-Match $r.Output 'agent\.scalar_to_obj' "warning names scalar type-conflict path"
        Assert-Match $r.Output 'agent\.array_to_obj' "warning names array type-conflict path"
        Assert-NotMatch $r.Output 'qa-fake-secret-key-cfg04' "conflict warning/output does not leak secret"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-05"; Run = {
    $newText = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "config\agent_settings.json"), $script:Utf8Strict)
    $oldObj = ConvertFrom-QaJsonText $newText
    foreach ($field in @("image_input", "vision_models", "image_history_rounds")) { [void]$oldObj.agent.PSObject.Properties.Remove($field) }
    [void]$oldObj.PSObject.Properties.Remove("computer_use")
    $oldObj.connection.api_key = "qa-fake-default-key-cfg05"
    $oldText = $oldObj | ConvertTo-Json -Depth 100
    $localText = @'
{
  "connection": {"api_key": "qa-fake-local-secret-cfg05"},
  "agent": {"image_input": true, "security_mode": "manual", "my_plugin": {"enabled": true}},
  "my_root": {"k": "keep"}
}
'@
    foreach ($mode in @("both", "local-only")) {
        $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid-$mode.zip") -Version "v9.9.9" -ConfigJson $newText
        $routes = @{}
        $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
        $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
        $srv = Start-QaServer $routes
        try {
            $target = Join-Path $script:CurrentCase "target-$mode"
            if ($mode -eq "both") {
                New-QaConfigInstall -Dir $target -Version "v0.10.1" -DefaultConfigJson $oldText -LocalConfigJson $localText
            } else {
                [void](New-QaDir (Join-Path $target "bin\Release"))
                [void](New-QaDir (Join-Path $target "config"))
                [IO.File]::WriteAllText((Join-Path $target "bin\Release\CLFCode.exe"), "old-exe", $script:Utf8NoBom)
                [IO.File]::WriteAllText((Join-Path $target "VERSION"), "v0.10.1`n", $script:Utf8NoBom)
                [IO.File]::WriteAllText((Join-Path $target "config\agent_settings.local.json"), $localText, $script:Utf8NoBom)
            }
            $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
            Assert-Equal $r.ExitCode 0 "existing local migration succeeds ($mode)"
            $defaultCfg = Read-QaConfig (Join-Path $target "config\agent_settings.json")
            $localCfg = Read-QaConfig (Join-Path $target "config\agent_settings.local.json")
            Assert-Equal $defaultCfg.agent.image_input $false "default config completed ($mode)"
            Assert-True (Test-QaHasProperty $defaultCfg.computer_use "enabled") "default config CUA section present ($mode)"
            Assert-NotMatch $r.Output 'qa-fake-default-key-cfg05|qa-fake-local-secret-cfg05' "output does not leak either config secret ($mode)"
            $localPath = Join-Path $target "config\agent_settings.local.json"
            Assert-Equal $localCfg.connection.api_key "qa-fake-local-secret-cfg05" "local existing fake key preserved ($mode)"
            Assert-Equal $localCfg.agent.image_input $true "local existing image_input true preserved ($mode)"
            Assert-Equal $localCfg.agent.security_mode "manual" "local existing security_mode preserved ($mode)"
            Assert-Equal $localCfg.agent.my_plugin.enabled $true "local custom nested field preserved ($mode)"
            Assert-Equal $localCfg.my_root.k "keep" "local custom root field preserved ($mode)"
            Assert-True (Test-QaHasProperty $localCfg.agent "vision_models") "local missing vision_models filled ($mode)"
            Assert-Equal $localCfg.agent.vision_models[0] "deepseek-flash" "local vision_models comes from template ($mode)"
            Assert-Equal $localCfg.agent.image_history_rounds 3 "local missing history rounds filled ($mode)"
            Assert-Equal $localCfg.computer_use.enabled $false "local missing CUA section filled disabled ($mode)"
            Assert-True (Test-QaHasProperty $localCfg "logging") "local missing unrelated template section also filled ($mode)"
            if ($mode -eq "both") {
                Assert-Equal $defaultCfg.connection.api_key "qa-fake-default-key-cfg05" "default existing fake key preserved, not local key"
                Assert-Equal $localCfg.connection.base_url "https://api.deepseek.com" "local missing base_url filled from template"
            } else {
                Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "config\agent_settings.json"), $script:Utf8Strict)) $newText "local-only upgrade retains fresh packaged default unchanged"
                Assert-Equal $localCfg.connection.base_url "https://api.deepseek.com" "local-only missing base_url filled from template"
            }
        } finally { Stop-QaServer $srv }
    }
}})

[void]$script:Tests.Add(@{ Id = "CFG-06"; Run = {
    $templateJson = '{"agent":{"image_input":false,"vision_models":["deepseek-flash"],"image_history_rounds":3},"computer_use":{"enabled":false}}'
    $oldComplete = "{`n    `"agent`" : {`r`n      `"image_input`": false, `"vision_models`": [`"deepseek-flash`"], `"image_history_rounds`": 3, `"my_custom`": `"keep-whitespace`"`r`n    },`r`n    `"computer_use`": {`"enabled`": false}, `"custom_root`": [1, 2]`r`n}`r`n"
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldComplete
        $defaultPath = Join-Path $target "config\agent_settings.json"
        $oldBytesHash = (Get-FileHash -LiteralPath $defaultPath -Algorithm SHA256).Hash
        $fixedTime = [datetime]::SpecifyKind([datetime]"2020-01-02T03:04:05", [DateTimeKind]::Utc)
        [IO.File]::SetLastWriteTimeUtc($defaultPath, $fixedTime)
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "complete old config upgrades successfully"
        Assert-Equal (Get-FileHash -LiteralPath $defaultPath -Algorithm SHA256).Hash $oldBytesHash "no missing fields => restored config bytes identical"
        Assert-Equal ([IO.File]::GetLastWriteTimeUtc($defaultPath)) $fixedTime "no missing fields => file mtime not rewritten"
        Assert-Equal ([IO.File]::ReadAllText($defaultPath, $script:Utf8Strict)) $oldComplete "unusual whitespace preserved byte-for-text when unchanged"
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $target "config\agent_settings.local.json"))) "no local created for complete default"
        [IO.File]::WriteAllText((Join-Path $target "VERSION"), "v9.0.0`n", $script:Utf8NoBom)
        [IO.File]::SetLastWriteTimeUtc($defaultPath, $fixedTime)
        $r2 = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r2.ExitCode 0 "repeat upgrade succeeds"
        Assert-Equal (Get-FileHash -LiteralPath $defaultPath -Algorithm SHA256).Hash $oldBytesHash "already complete config remains identical on repeat upgrade"
        Assert-Equal ([IO.File]::GetLastWriteTimeUtc($defaultPath)) $fixedTime "repeat upgrade still does not rewrite complete config"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-07"; Run = {
    $templateJson = '{"agent":{"image_input":false,"vision_models":["deepseek-flash"],"image_history_rounds":3},"computer_use":{"enabled":false}}'
    $oldText = @'
{
  "connection": {"base_url": "https://api.example.invalid", "api_key": "qa-fake-secret-key-cfg07"},
  "agent": {
    "security_mode": "manual",
    "custom": {
      "text": "\u4e2d\u6587 \ud83d\ude00 <tag> & ok",
      "utc": "2026-12-16T12:34:56Z",
      "offset": "2026-12-16T12:34:56+08:00",
      "frac": "2026-12-16T12:34:56.1234567Z",
      "decimal": 1.2300,
      "big": 9223372036854775807,
      "sci": 1e-7,
      "flag": true,
      "nothing": null,
      "emptyObj": {},
      "emptyArr": [],
      "oneArr": ["only"],
      "manyArr": [1, "two", {"k": "v"}]
    }
  },
  "user_root": ["keep", {"nested": [true, false, null]}]
}
'@
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldText
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "complex custom values survive migration rewrite"
        $cfgPath = Join-Path $target "config\agent_settings.json"
        $cfg = Read-QaConfig $cfgPath
        Assert-Equal $cfg.agent.image_input $false "new image_input added in complex rewrite"
        Assert-Equal $cfg.agent.vision_models[0] "deepseek-flash" "new vision_models added in complex rewrite"
        Assert-Equal $cfg.agent.image_history_rounds 3 "new history rounds added in complex rewrite"
        Assert-Equal $cfg.computer_use.enabled $false "new CUA section added in complex rewrite"
        $expectedText = [string][char]0x4E2D + [string][char]0x6587 + " " + [char]::ConvertFromUtf32(0x1F600) + " <tag> & ok"
        Assert-Equal $cfg.agent.custom.text $expectedText "Unicode, emoji and HTML-like custom string decode equal"
        Assert-Equal $cfg.agent.custom.utc "2026-12-16T12:34:56Z" "UTC-style custom string remains exact, not DateTime"
        Assert-Equal $cfg.agent.custom.offset "2026-12-16T12:34:56+08:00" "offset custom date string remains exact, not normalized"
        Assert-Equal $cfg.agent.custom.frac "2026-12-16T12:34:56.1234567Z" "fractional timestamp string remains exact"
        Assert-Equal ([decimal]$cfg.agent.custom.decimal) ([decimal]"1.23") "custom decimal numeric value preserved"
        Assert-Equal ([string]$cfg.agent.custom.big) "9223372036854775807" "custom large integer not rounded"
        Assert-True ([math]::Abs([double]$cfg.agent.custom.sci - 1e-7) -lt 1e-15) "custom scientific number value preserved"
        Assert-Equal $cfg.agent.custom.flag $true "custom true preserved"
        Assert-True (Test-QaHasProperty $cfg.agent.custom "nothing") "custom null property still present"
        Assert-Equal (@($cfg.agent.custom.emptyObj.PSObject.Properties).Count) 0 "custom empty object preserved"
        Assert-Equal $cfg.agent.custom.emptyArr.Count 0 "custom empty array preserved"
        Assert-Equal $cfg.agent.custom.oneArr.Count 1 "custom single-element array stays array"
        Assert-Equal $cfg.agent.custom.oneArr[0] "only" "single-element array value exact"
        Assert-Equal $cfg.agent.custom.manyArr.Count 3 "custom mixed array length preserved"
        Assert-Equal $cfg.agent.custom.manyArr[1] "two" "custom mixed array scalar preserved"
        Assert-Equal $cfg.agent.custom.manyArr[2].k "v" "custom mixed array object preserved"
        Assert-Equal $cfg.user_root.Count 2 "custom root array preserved"
        Assert-Equal $cfg.user_root[1].nested.Count 3 "deep custom mixed array preserved"
        Assert-True (-not $cfg.user_root[1].nested[2]) "custom nested null preserved"
        $raw = [IO.File]::ReadAllText($cfgPath, $script:Utf8Strict)
        Assert-Match $raw '"utc":\s*"2026-12-16T12:34:56Z"' "rewritten raw JSON retains original date-style text"
        Assert-Match $raw '"frac":\s*"2026-12-16T12:34:56\.1234567Z"' "rewritten raw JSON retains fractional date text"
        Assert-NotMatch $r.Output 'qa-fake-secret-key-cfg07' "complex rewrite output never leaks fake API key"
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-08"; Run = {
    $templateJson = '{"agent":{"image_input":false,"vision_models":["deepseek-flash"],"image_history_rounds":3},"computer_use":{"enabled":false}}'
    $oldValid = '{"agent":{"security_mode":"manual"}}'
    $localValid = '{"connection":{"api_key":"qa-fake-local-secret-cfg08"},"agent":{"security_mode":"manual","image_input":true}}'
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        foreach ($mode in @("bad-default-json", "array-root-default", "invalid-utf8-default", "bad-local-json", "array-root-local")) {
            $target = Join-Path $script:CurrentCase "target-$mode"
            $defaultPath = Join-Path $target "config\agent_settings.json"
            $localPath = Join-Path $target "config\agent_settings.local.json"
            $badIsDefault = $mode -like "bad-default*" -or $mode -eq "array-root-default" -or $mode -eq "invalid-utf8-default"
            if ($badIsDefault) {
                New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldValid -LocalConfigJson $localValid
                if ($mode -eq "bad-default-json") { [IO.File]::WriteAllText($defaultPath, '{"agent": {', $script:Utf8NoBom) }
                elseif ($mode -eq "array-root-default") { [IO.File]::WriteAllText($defaultPath, '[{"agent":{}}]', $script:Utf8NoBom) }
                else { [IO.File]::WriteAllBytes($defaultPath, [byte[]](0x7B,0x22,0x61,0x67,0x65,0x6E,0x74,0x22,0x3A,0x22,0xFF,0xFE,0x22,0x7D)) }
                $badPath = $defaultPath
            } else {
                New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldValid -LocalConfigJson $localValid
                if ($mode -eq "bad-local-json") { [IO.File]::WriteAllText($localPath, '{"agent":', $script:Utf8NoBom) }
                else { [IO.File]::WriteAllText($localPath, '["not","an","object"]', $script:Utf8NoBom) }
                $badPath = $localPath
            }
            $badHash = (Get-FileHash -LiteralPath $badPath -Algorithm SHA256).Hash
            $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
            Assert-Equal $r.ExitCode 0 "invalid config case $mode does not fail installation"
            Assert-Equal (Get-FileHash -LiteralPath $badPath -Algorithm SHA256).Hash $badHash "invalid config remains byte-identical ($mode)"
            $goodPath = if ($badIsDefault) { $localPath } else { $defaultPath }
            $goodCfg = Read-QaConfig $goodPath
            Assert-True (Test-QaHasProperty $goodCfg.agent "vision_models") "other valid config still supplemented ($mode)"
            Assert-True (Test-QaHasProperty $goodCfg.computer_use "enabled") "other valid file gains new section ($mode)"
            if ($badIsDefault) { Assert-Equal $goodCfg.agent.image_input $true "existing local true preserved while default invalid ($mode)" }
            Assert-NotMatch $r.Output 'qa-fake-local-secret-cfg08' "invalid-config warning does not leak local fake key ($mode)"
            Assert-Equal (@(Get-ChildItem -LiteralPath (Join-Path $target "config") -Force | Where-Object { $_.Name -like "*.clfmigrate-*" }).Count) 0 "invalid config leaves no migration temp ($mode)"
        }
    } finally { Stop-QaServer $srv }
}})

[void]$script:Tests.Add(@{ Id = "CFG-09"; Run = {
    $templateJson = '{"agent":{"image_input":false,"vision_models":["deepseek-flash"],"image_history_rounds":3},"computer_use":{"enabled":false}}'
    $oldDefault = '{"agent":{"security_mode":"manual"},"keep":"default-readonly"}'
    $oldLocal = '{"agent":{"image_input":true},"keep":"local-writable"}'
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $templateJson
    $routes = @{}
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    $readonlyPath = $null
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v9.0.0" -DefaultConfigJson $oldDefault -LocalConfigJson $oldLocal
        $defaultPath = Join-Path $target "config\agent_settings.json"
        $localPath = Join-Path $target "config\agent_settings.local.json"
        $readonlyPath = $defaultPath
        [IO.File]::SetAttributes($defaultPath, [IO.FileAttributes]::ReadOnly)
        $beforeHash = (Get-FileHash -LiteralPath $defaultPath -Algorithm SHA256).Hash
        $r = Invoke-QaChild (Get-QaLocalInstallPath $srv) $target
        Assert-Equal $r.ExitCode 0 "migration write failure remains nonfatal to installation"
        Assert-Equal ((Get-Content -LiteralPath (Join-Path $target "VERSION") -Raw).Trim()) "v9.9.9" "new version installed despite readonly old config"
        Assert-True (Test-Path -LiteralPath (Join-Path $target "uninstall.ps1")) "post-install steps still complete after migration warning"
        Assert-Equal (Get-FileHash -LiteralPath $defaultPath -Algorithm SHA256).Hash $beforeHash "failed migration leaves readonly file byte-identical"
        $localCfg = Read-QaConfig $localPath
        Assert-True (Test-QaHasProperty $localCfg.agent "vision_models") "other writable config still supplemented independently"
        Assert-True (Test-QaHasProperty $localCfg.computer_use "enabled") "other config gains missing section despite sibling failure"
        Assert-Equal $localCfg.agent.image_input $true "other config existing true kept"
        Assert-Match $r.Output 'agent_settings\.json' "output identifies default config warning"
        Assert-Equal (@(Get-ChildItem -LiteralPath (Join-Path $target "config") -Force | Where-Object { $_.Name -like "*.clfmigrate-*" }).Count) 0 "failed replace leaves no temp migration file"
    } finally {
        if ($readonlyPath) { $candidate = Join-Path $readonlyPath ""; if (Test-Path -LiteralPath $readonlyPath) { try { [IO.File]::SetAttributes($readonlyPath, [IO.FileAttributes]::Normal) } catch {} } }
        Stop-QaServer $srv
    }
}})

[void]$script:Tests.Add(@{ Id = "CFG-10"; Run = {
    $newText = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "config\agent_settings.json"), $script:Utf8Strict)
    $oldObj = ConvertFrom-QaJsonText $newText
    foreach ($field in @("image_input", "vision_models", "image_history_rounds")) { [void]$oldObj.agent.PSObject.Properties.Remove($field) }
    [void]$oldObj.PSObject.Properties.Remove("computer_use")
    $oldObj.connection.api_key = "qa-fake-default-key-cfg10"
    $oldText = $oldObj | ConvertTo-Json -Depth 100
    $localText = '{"connection":{"api_key":"qa-fake-local-secret-cfg10"},"agent":{"security_mode":"manual"},"mine":{"keep":true}}'
    $zip = New-QaZip -Path (Join-Path $script:CurrentCase "valid.zip") -Version "v9.9.9" -ConfigJson $newText
    $routes = @{}
    $routes["/gitee/raw/install.ps1"] = @{ status = 200; body = (Get-QaServedInstallTemplate) }
    $routes["/gitee/raw/VERSION"] = @{ status = 200; body = "v9.9.9`n" }
    $routes["/gitee/releases/download/v9.9.9/CLFCode-v9.9.9-win64.zip"] = @{ status = 200; file = $zip }
    $srv = Start-QaServer $routes
    try {
        $target = Join-Path $script:CurrentCase "target"
        New-QaConfigInstall -Dir $target -Version "v0.10.1" -DefaultConfigJson $oldText -LocalConfigJson $localText
        $r = Invoke-QaChild (Get-QaLocalUpgradePath $srv) $target
        Assert-Equal $r.ExitCode 0 "upgrade wrapper invokes installer migration successfully"
        $defaultCfg = Read-QaConfig (Join-Path $target "config\agent_settings.json")
        $localCfg = Read-QaConfig (Join-Path $target "config\agent_settings.local.json")
        Assert-Equal $defaultCfg.agent.vision_models[0] "deepseek-flash" "default supplemented through upgrade wrapper"
        Assert-Equal $defaultCfg.computer_use.enabled $false "default CUA disabled default added through wrapper"
        Assert-Equal $defaultCfg.connection.api_key "qa-fake-default-key-cfg10" "default existing fake key preserved through wrapper"
        Assert-Equal $localCfg.agent.security_mode "manual" "local existing custom value preserved through wrapper"
        Assert-Equal $localCfg.connection.api_key "qa-fake-local-secret-cfg10" "local existing fake key preserved through wrapper"
        Assert-Equal $localCfg.agent.image_input $false "local missing image_input filled through wrapper"
        Assert-Equal $localCfg.mine.keep $true "local custom field preserved through wrapper"
        Assert-Equal ([IO.File]::ReadAllText((Join-Path $target "doc\contextHistory\session.sentinel"))) "preserve-history-v0.10.1" "existing history sentinel preserved alongside migration"
        Assert-NotMatch $r.Output 'qa-fake-default-key-cfg10|qa-fake-local-secret-cfg10' "wrapper+installer output does not leak keys"
        $readme = [IO.File]::ReadAllText((Join-Path $script:RepoRoot "README.md"), [Text.Encoding]::UTF8)
        Assert-Match $readme 'agent_settings\.local\.json' "README documents which config files are supplemented"
        Assert-Match $readme 'image_history_rounds|computer_use' "README explains missing newly added template fields are filled"
    } finally { Stop-QaServer $srv }
}})

# === TEST RUNNER ===
try {
    [void](New-QaDir $script:RunRoot)
    foreach ($t in $script:Tests) {
        if ($t.Id -notlike $Filter) { continue }
        $script:CurrentCase = New-QaDir (Join-Path $script:RunRoot $t.Id)
        $started = Get-Date
        try {
            & $t.Run
            $script:Passed++
            $elapsed = [math]::Round(((Get-Date) - $started).TotalSeconds, 2)
            Write-Output ("PASS {0} ({1}s)" -f $t.Id, $elapsed)
            [void]$script:Results.Add("PASS $($t.Id) $elapsed")
        } catch {
            $script:Failed++
            $elapsed = [math]::Round(((Get-Date) - $started).TotalSeconds, 2)
            $where = "line $($_.InvocationInfo.ScriptLineNumber)"
            Write-Output ("FAIL {0} ({1}s): {2} [{3}]" -f $t.Id, $elapsed, $_.Exception.Message, $where)
            [void]$script:Results.Add("FAIL $($t.Id) $elapsed $($_.Exception.Message)")
        } finally {
            foreach ($srv in @($script:ActiveServers)) { Stop-QaServer $srv }
            $script:ActiveServers.Clear()
        }
    }
} finally {
    foreach ($srv in @($script:ActiveServers)) { Stop-QaServer $srv }
    $realAfter = [pscustomobject]@{
        UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
        Exists = Test-Path -LiteralPath $realRoot
        ExeHash = if (Test-Path -LiteralPath $realExe) { (Get-FileHash -LiteralPath $realExe -Algorithm SHA256).Hash } else { $null }
        Version = if (Test-Path -LiteralPath (Join-Path $realRoot "VERSION")) { (Get-Content -LiteralPath (Join-Path $realRoot "VERSION") -Raw).Trim() } else { $null }
    }
    $sameReal = ($realAfter.UserPath -ceq $script:RealBefore.UserPath) -and ($realAfter.Exists -eq $script:RealBefore.Exists) -and ($realAfter.ExeHash -eq $script:RealBefore.ExeHash) -and ($realAfter.Version -eq $script:RealBefore.Version)
    if (-not $sameReal) {
        Write-Output "FAIL REAL-ISOLATION: real install or user PATH changed during QA"
        $script:Failed++
    } else {
        Write-Output "PASS REAL-ISOLATION: real install and user PATH unchanged"
    }
    if (Test-Path -LiteralPath $script:RunRoot) { Remove-Item -LiteralPath $script:RunRoot -Recurse -Force -ErrorAction SilentlyContinue }
}
$total = [math]::Round(((Get-Date) - $script:TotalStarted).TotalSeconds, 2)
Write-Output ("SUMMARY engine='{0}' passed={1} failed={2} assertions={3} elapsed={4}s" -f $script:EngineName, $script:Passed, $script:Failed, $script:Assertions, $total)
if ($script:Passed -eq 0 -and $script:Failed -eq 0) { Write-Output "No cases matched filter '$Filter'"; exit 2 }
if ($script:Failed -gt 0) { exit 1 }
exit 0

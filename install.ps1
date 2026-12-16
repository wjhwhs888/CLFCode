# CLFCode Windows 安装脚本
# 用法: irm https://gitee.com/sherlock0923/CLFCode/raw/master/install.ps1 | iex
# 备用（Gitee raw 不可用）: irm https://raw.githubusercontent.com/wjhwhs888/CLFCode/master/install.ps1 | iex
#
# 安装到 %USERPROFILE%\CLFCode，自动添加到用户 PATH，无需管理员权限
#
# 2026-09-22 加固（S1-S6，唯一权威实现；upgrade.ps1 已薄壳化调用本脚本 -Upgrade）：
#   S1 前置占用探测（关键文件独占打开试探；命中即退出，零破坏发生）
#   S2 删目录改"改名后删"（同卷 rename——锁文件不锁目录；唯一递归删除
#      推迟到新版本装好之后，对象是新名字的旧目录；失败路径自动回滚）
#   S3 安装 Move 前断言目标不存在（消除嵌套安装潜伏缺陷）
#   S4 备份清理收敛：成功路径删除、失败路径保留 1 份并提示路径
#   S6 卸载模板加固：Stop + 撞锁明确报错退出（不再"半删后假报完成"）
#
# ⚠ 本脚本执行路径：irm ... | iex（官方路径）。不含 BOM（iex 不兼容 BOM）、
#   不含 param() 块（iex 不支持）——若需本地 -File 执行请用 PowerShell 7+。

$ErrorActionPreference = "Stop"

$REPO_OWNER = "sherlock0923"
$REPO_NAME  = "CLFCode"
$GITHUB_OWNER = "wjhwhs888"

# 下载来源集中定义：Gitee 主，GitHub 官方自动镜像兜底（均匿名 HTTPS）
$GITEE_RAW_BASE      = "https://gitee.com/$REPO_OWNER/$REPO_NAME/raw/master"
$GITEE_RELEASE_BASE  = "https://gitee.com/$REPO_OWNER/$REPO_NAME/releases/download"
$GITEE_API_TAGS_BASE = "https://gitee.com/api/v5/repos/$REPO_OWNER/$REPO_NAME/releases/tags"
$GITHUB_RAW_BASE     = "https://raw.githubusercontent.com/$GITHUB_OWNER/$REPO_NAME/master"
$GITHUB_RELEASE_BASE = "https://github.com/$GITHUB_OWNER/$REPO_NAME/releases/download"
$GITHUB_API_TAGS_BASE = "https://api.github.com/repos/$GITHUB_OWNER/$REPO_NAME/releases/tags"
$GITHUB_API_LATEST   = "https://api.github.com/repos/$GITHUB_OWNER/$REPO_NAME/releases/latest"
$CLF_VERSION_PATTERN = '^v[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?$'

# 测试钩子（V1-V4 验证用）：未设置时行为与默认完全一致
$INSTALL_DIR = if ($env:CLFCODE_TEST_INSTALL_DIR) { $env:CLFCODE_TEST_INSTALL_DIR }
               else { "$env:USERPROFILE\CLFCode" }
$SKIP_PATH    = [bool]$env:CLFCODE_TEST_SKIP_PATH

# S1：关键文件清单（独占打开探测占用；文件不存在则跳过）
$PROBE_FILES = @("bin\Release\CLFCode.exe", "doc\log\clf_agent.log")
$DATA_DIRS   = @("config", "doc\contextHistory", "doc\log", "doc\debug")
$binDir      = "$INSTALL_DIR\bin\Release"

Write-Host "● CLFCode 安装程序" -ForegroundColor Cyan
Write-Host "  安装目录: $INSTALL_DIR"
Write-Host ""

# ── 下载与校验（只负责取得正确版本；安装/回滚仍由下方原流程负责） ──
function Get-ClfBriefError {
    param($ErrorRecord)
    $msg = [string]$ErrorRecord.Exception.Message
    $msg = ($msg -replace '\s+', ' ').Trim()
    if ($msg.Length -gt 240) { return $msg.Substring(0, 240) + '...' }
    return $msg
}

function Get-ClfRemoteVersion {
    param([object[]]$Sources)
    $failures = New-Object System.Collections.ArrayList
    foreach ($source in $Sources) {
        try {
            if ($source.Kind -eq "GitHubRelease") {
                # GitHub 只在 Gitee 失败后作回退；用带显式头的匿名 REST，
                # 不依赖在本机 .NET/PowerShell 栈上不稳定的 raw 主机。
                $release = Invoke-RestMethod -Uri $source.Url -Headers $source.Headers -TimeoutSec 10
                $value = ([string]$release.tag_name).Trim()
                if (-not $value) { throw "响应缺少 tag_name" }
            } else {
                $raw = Invoke-RestMethod -Uri $source.Url -TimeoutSec 10
                if (-not ($raw -is [string])) { throw "响应不是文本版本号" }
                $value = $raw.Trim()
            }
            if ($value -notmatch $CLF_VERSION_PATTERN) { throw "版本号格式无效: $value" }
            if ($failures.Count -gt 0) {
                Write-Host "  已改用 $($source.Name) 镜像" -ForegroundColor Yellow
            }
            return [pscustomobject]@{ Version = $value; Source = $source.Name }
        } catch {
            $msg = Get-ClfBriefError $_
            [void]$failures.Add("$($source.Name): $msg")
            Write-Host "  ⚠ $($source.Name) 获取版本失败: $msg" -ForegroundColor Yellow
        }
    }
    throw "无法获取版本信息（已尝试 Gitee、GitHub）：$($failures -join '；')"
}

function Test-ClfReleasePackage {
    param([string]$Path, [string]$Version)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return [pscustomobject]@{ Ok = $false; Reason = "下载文件不存在" }
    }
    if ((Get-Item -LiteralPath $Path).Length -lt 22) {
        return [pscustomobject]@{ Ok = $false; Reason = "下载文件过小，不是有效 ZIP" }
    }
    try {
        Add-Type -AssemblyName System.IO.Compression.FileSystem -ErrorAction Stop
        $archive = [System.IO.Compression.ZipFile]::OpenRead((Get-Item -LiteralPath $Path).FullName)
        try {
            $entries = @{}
            foreach ($entry in $archive.Entries) {
                $entries[$entry.FullName.Replace('\', '/')] = $entry
            }
            $exeName = "CLFCode-$Version/bin/Release/CLFCode.exe"
            $verName = "CLFCode-$Version/VERSION"
            if (-not $entries.ContainsKey($exeName) -or $entries[$exeName].Length -le 0) {
                return [pscustomobject]@{ Ok = $false; Reason = "ZIP 中缺少 $Version 的 CLFCode.exe" }
            }
            if (-not $entries.ContainsKey($verName)) {
                return [pscustomobject]@{ Ok = $false; Reason = "ZIP 中缺少 $Version 的 VERSION" }
            }
            $reader = [System.IO.StreamReader]::new($entries[$verName].Open(), [System.Text.Encoding]::UTF8, $true)
            try { $actualVersion = $reader.ReadToEnd().Trim() } finally { $reader.Dispose() }
            if ($actualVersion -cne $Version) {
                return [pscustomobject]@{ Ok = $false; Reason = "ZIP 版本为 '$actualVersion'，期望 '$Version'" }
            }
            return [pscustomobject]@{ Ok = $true; Reason = "" }
        } finally {
            $archive.Dispose()
        }
    } catch {
        return [pscustomobject]@{ Ok = $false; Reason = "下载内容不是有效的发布 ZIP: $(Get-ClfBriefError $_)" }
    }
}

function Get-ClfReleasePackage {
    param([string]$Version, [string]$PreferredSource, [string]$ZipPath)
    $assetName = "CLFCode-$Version-win64.zip"
    $providers = @{
        "Gitee" = [pscustomobject]@{
            Name = "Gitee"; Label = "Gitee"
            DirectUrl = "$GITEE_RELEASE_BASE/$Version/$assetName"
            ApiUrl = "$GITEE_API_TAGS_BASE/$Version"
            Headers = @{ "User-Agent" = "CLFCode-Installer"; "Accept" = "application/json" }
        }
        "GitHub" = [pscustomobject]@{
            Name = "GitHub"; Label = "GitHub 镜像"
            DirectUrl = "$GITHUB_RELEASE_BASE/$Version/$assetName"
            ApiUrl = "$GITHUB_API_TAGS_BASE/$Version"
            Headers = @{ "User-Agent" = "CLFCode-Installer"; "Accept" = "application/vnd.github+json" }
        }
    }
    # 最近成功取得版本的来源优先，避免 Gitee 已不可达时再为下载空等一轮。
    $order = if ($PreferredSource -eq "GitHub") {
        @($providers["GitHub"], $providers["Gitee"])
    } else {
        @($providers["Gitee"], $providers["GitHub"])
    }
    $failures = New-Object System.Collections.ArrayList
    for ($i = 0; $i -lt $order.Count; $i++) {
        $provider = $order[$i]
        # 每个来源：直链优先；直链失败才查该来源同一 tag 的 API 资产。
        try {
            if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
            Invoke-WebRequest -Uri $provider.DirectUrl -OutFile $ZipPath -TimeoutSec 300
            $check = Test-ClfReleasePackage -Path $ZipPath -Version $Version
            if (-not $check.Ok) { throw $check.Reason }
            return [pscustomobject]@{ Path = $ZipPath; Source = $provider.Name; Label = $provider.Label; Via = "直链" }
        } catch {
            $msg = Get-ClfBriefError $_
            [void]$failures.Add("$($provider.Name) 直链: $msg")
            Write-Host "  ⚠ $($provider.Name) 直链下载失败: $msg" -ForegroundColor Yellow
            if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force -ErrorAction SilentlyContinue }
        }
        try {
            Write-Host "  正在尝试 $($provider.Name) 发布 API..." -ForegroundColor Gray
            $releaseInfo = Invoke-RestMethod -Uri $provider.ApiUrl -Method Get -Headers $provider.Headers -TimeoutSec 10
            $asset = @($releaseInfo.assets) | Where-Object { $_.name -ceq $assetName } | Select-Object -First 1
            if (-not $asset) { throw "未找到精确资产 $assetName" }
            $assetUrl = [string]$asset.browser_download_url
            if (-not $assetUrl) { throw "资产没有下载地址" }
            if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
            Invoke-WebRequest -Uri $assetUrl -OutFile $ZipPath -TimeoutSec 300
            $check = Test-ClfReleasePackage -Path $ZipPath -Version $Version
            if (-not $check.Ok) { throw $check.Reason }
            return [pscustomobject]@{ Path = $ZipPath; Source = $provider.Name; Label = $provider.Label; Via = "API" }
        } catch {
            $msg = Get-ClfBriefError $_
            [void]$failures.Add("$($provider.Name) API: $msg")
            Write-Host "  ⚠ $($provider.Name) API 备用失败: $msg" -ForegroundColor Yellow
            if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force -ErrorAction SilentlyContinue }
        }
        if ($i -lt $order.Count - 1) {
            $nextName = $order[$i + 1].Name
            if ($nextName -eq "GitHub") {
                Write-Host "  ⚠ $($provider.Name) 发布包下载失败，切换 GitHub 镜像..." -ForegroundColor Yellow
            } else {
                Write-Host "  ⚠ $($provider.Name) 发布包下载失败，尝试 $nextName..." -ForegroundColor Yellow
            }
        }
    }
    if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force -ErrorAction SilentlyContinue }
    throw "发布包下载失败（已尝试 Gitee、GitHub）：$($failures -join '；')"
}

# ── 升级配置字段补齐（只加缺失键；不改已有值/自定义字段；运行时优先级不变） ──
function Read-ClfConfigObject {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return [pscustomobject]@{ Ok = $false; Object = $null; Error = "文件不存在" }
    }
    try {
        $utf8Strict = [System.Text.UTF8Encoding]::new($false, $true)
        $text = [System.IO.File]::ReadAllText($Path, $utf8Strict)
        if ([string]::IsNullOrWhiteSpace($text)) {
            return [pscustomobject]@{ Ok = $false; Object = $null; Error = "文件为空" }
        }
        $trimmed = $text.TrimStart([char]0xFEFF).TrimStart()
        if (-not $trimmed.StartsWith("{", [System.StringComparison]::Ordinal)) {
            return [pscustomobject]@{ Ok = $false; Object = $null; Error = "根不是 JSON 对象" }
        }
        if ((Get-Command ConvertFrom-Json).Parameters.ContainsKey("DateKind")) {
            # PS7 默认会日期化 ISO 字符串；自定义字段的字符串必须保持字符串。
            $obj = $text | ConvertFrom-Json -DateKind String
        } else {
            $obj = $text | ConvertFrom-Json
        }
        if (-not ($obj -is [pscustomobject])) {
            return [pscustomobject]@{ Ok = $false; Object = $null; Error = "根不是 JSON 对象" }
        }
        return [pscustomobject]@{ Ok = $true; Object = $obj; Error = "" }
    } catch {
        # 不回显解析器消息/原文件内容，避免把配置值或密钥写进安装输出。
        return [pscustomobject]@{ Ok = $false; Object = $null; Error = "无法读取为有效的 UTF-8 JSON 对象" }
    }
}

function Get-ClfConfigLeafPaths {
    param($Value, [string]$Path)
    if ($Value -is [pscustomobject]) {
        $count = 0
        foreach ($prop in $Value.PSObject.Properties) {
            $count++
            Get-ClfConfigLeafPaths -Value $prop.Value -Path "$Path.$($prop.Name)"
        }
        if ($count -eq 0) { return $Path }
        return
    }
    return $Path
}

function Add-ClfConfigMissingFields {
    param(
        [pscustomobject]$Template,
        [pscustomobject]$Target,
        [System.Collections.ArrayList]$Added,
        [System.Collections.ArrayList]$Conflicts,
        [string]$Prefix = ""
    )
    foreach ($tplProp in $Template.PSObject.Properties) {
        $name = $tplProp.Name
        $path = if ($Prefix) { "$Prefix.$name" } else { $name }
        $tplVal = $tplProp.Value
        $targetProp = $null
        foreach ($p in $Target.PSObject.Properties) {
            if ($p.Name -ceq $name) { $targetProp = $p; break }
        }
        if ($null -eq $targetProp) {
            # 缺失属性（对象整体或数组/标量）加入模板值；只记录叶字段路径。
            Add-Member -InputObject $Target -MemberType NoteProperty -Name $name -Value $tplVal
            $leafPaths = @(Get-ClfConfigLeafPaths -Value $tplVal -Path $path)
            if ($leafPaths.Count -eq 0) { [void]$Added.Add($path) }
            else { foreach ($leaf in $leafPaths) { [void]$Added.Add($leaf) } }
        } elseif ($tplVal -is [pscustomobject]) {
            if ($targetProp.Value -is [pscustomobject]) {
                Add-ClfConfigMissingFields -Template $tplVal -Target $targetProp.Value -Added $Added -Conflicts $Conflicts -Prefix $path
            } else {
                # 已有非对象值阻挡下钻：保留用户值，不替换成模板对象。
                [void]$Conflicts.Add($path)
            }
        }
        # 模板是数组/标量且目标已有同名属性：一律保留目标值（包括空值、非同类型值）。
    }
}

function Repair-ClfConfigFile {
    param([pscustomobject]$Template, [string]$Path)
    $warnings = New-Object System.Collections.ArrayList
    $added = New-Object System.Collections.ArrayList
    $conflicts = New-Object System.Collections.ArrayList
    $name = Split-Path -Leaf $Path
    try {
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
            return [pscustomobject]@{ Name = $name; Status = "NotFound"; Added = @(); Warnings = @() }
        }
        $read = Read-ClfConfigObject -Path $Path
        if (-not $read.Ok) {
            [void]$warnings.Add($read.Error)
            return [pscustomobject]@{ Name = $name; Status = "Skipped"; Added = @(); Warnings = @($warnings) }
        }
        Add-ClfConfigMissingFields -Template $Template -Target $read.Object -Added $added -Conflicts $conflicts
        foreach ($conflict in $conflicts) {
            [void]$warnings.Add("类型冲突，保留已有值并跳过: $conflict")
        }
        if ($added.Count -eq 0) {
            return [pscustomobject]@{ Name = $name; Status = "Unchanged"; Added = @(); Warnings = @($warnings) }
        }
        $tmp = Join-Path (Split-Path -Parent $Path) (".$name.clfmigrate-$([guid]::NewGuid().ToString('N')).tmp")
        try {
            $json = ($read.Object | ConvertTo-Json -Depth 100) + "`n"
            [System.IO.File]::WriteAllText($tmp, $json, [System.Text.UTF8Encoding]::new($false))
            # 用真正的 null 引用：PowerShell 会把裸 $null 绑成空字符串，导致三参数 Replace 报 path empty。
            [System.IO.File]::Replace($tmp, $Path, [NullString]::Value)
        } catch {
            if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue }
            [void]$warnings.Add("写回失败，保留原文件: $(Get-ClfBriefError $_)")
            return [pscustomobject]@{ Name = $name; Status = "Skipped"; Added = @(); Warnings = @($warnings) }
        }
        return [pscustomobject]@{ Name = $name; Status = "Updated"; Added = @($added); Warnings = @($warnings) }
    } catch {
        [void]$warnings.Add("配置补齐异常，保留原文件: $(Get-ClfBriefError $_)")
        return [pscustomobject]@{ Name = $name; Status = "Skipped"; Added = @(); Warnings = @($warnings) }
    }
}

# ── S1：占用探测（先于一切删除动作；命中即退出，目录零改动） ──
function Test-ClfFileLocked {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    try {
        $fs = [System.IO.File]::Open($Path, 'Open', 'ReadWrite', 'None')
        $fs.Dispose()
        return $false
    } catch [System.IO.IOException] { return $true }
}

function Assert-ClfNotLocked {
    foreach ($rel in $PROBE_FILES) {
        $p = Join-Path $INSTALL_DIR $rel
        if (Test-ClfFileLocked $p) {
            Write-Host "  ✗ 文件被占用: $p" -ForegroundColor Red
            Write-Host "    请先退出正在运行的 CLFCode（或占用该文件的进程）后重试" -ForegroundColor Yellow
            throw "安装/升级已中止：文件被占用 $p"
        }
    }
}

# ── S2：删目录改"改名后删"（Directory.Move 真 rename，原子切换；失败即退出，
#    绝不半删。注意：Windows 下目录内文件被独占锁时 rename 会被拒绝——
#    这正好把"占用"挡在破坏动作之前，零破坏中止） ──
function Move-ClfOldAside {
    $old = "$INSTALL_DIR.old-$([guid]::NewGuid().ToString('N'))"
    [System.IO.Directory]::Move($INSTALL_DIR, $old)
    return $old
}

function Remove-ClfOldBestEffort {
    param([string]$Old)
    try {
        Remove-Item -Path $Old -Recurse -Force
    } catch {
        Write-Host "  ⚠ 旧版本目录未能删除（仍有文件被占用）: $Old" -ForegroundColor Yellow
        Write-Host "    新版本已装好；确认无误后可手动删除该目录" -ForegroundColor Gray
    }
}

# ── S3：安装 Move（目标不存在断言——不再依赖"上一步删干净了"） ──
function Install-ClfData {
    param([string]$ExtractDir)
    if (Test-Path -LiteralPath $INSTALL_DIR) {
        throw "安装目录已存在（$INSTALL_DIR）——中止，避免嵌套安装"
    }
    $inner = Get-ChildItem -Path $ExtractDir -Directory | Select-Object -First 1
    if ($inner) { Move-Item -Path $inner.FullName -Destination $INSTALL_DIR }
    else        { Move-Item -Path $ExtractDir -Destination $INSTALL_DIR }
}

# ── 1. 获取最新版本号 ──
Write-Host "  正在查询最新版本..." -ForegroundColor Gray
$versionSources = @(
    [pscustomobject]@{ Name = "Gitee";  Url = "$GITEE_RAW_BASE/VERSION" },
    [pscustomobject]@{
        Name = "GitHub"; Kind = "GitHubRelease"; Url = $GITHUB_API_LATEST
        Headers = @{ "User-Agent" = "CLFCode-Installer"; "Accept" = "application/vnd.github+json" }
    }
)
try {
    $versionInfo = Get-ClfRemoteVersion -Sources $versionSources
} catch {
    Write-Host "  ✗ $($_.Exception.Message)" -ForegroundColor Red
    Write-Host "  Gitee 发布页: https://gitee.com/$REPO_OWNER/$REPO_NAME/releases" -ForegroundColor Yellow
    Write-Host "  GitHub 发布页: https://github.com/$GITHUB_OWNER/$REPO_NAME/releases" -ForegroundColor Yellow
    Write-Host "  请稍后重试，或从上述发布页手动下载完整包。" -ForegroundColor Yellow
    throw
}
$latestVersion = $versionInfo.Version
$versionSource = $versionInfo.Source
Write-Host "  最新版本: $latestVersion" -ForegroundColor Green

# ── 1.5 检查本地已安装版本 ──
$localVersionPath = "$INSTALL_DIR\VERSION"
$localVersion = ""
$updateAvailable = $true
if (Test-Path -LiteralPath $localVersionPath) {
    $localVersion = (Get-Content $localVersionPath -Raw).Trim()
    if ($localVersion -eq $latestVersion) {
        Write-Host ""
        Write-Host "✔ 已是最新版本 ($localVersion)" -ForegroundColor Green
        Write-Host "  升级（Gitee）: irm $GITEE_RAW_BASE/upgrade.ps1 | iex" -ForegroundColor Gray
        Write-Host "  升级（GitHub 备用）: irm $GITHUB_RAW_BASE/upgrade.ps1 | iex" -ForegroundColor Gray
        Write-Host "  卸载: & `$env:USERPROFILE\CLFCode\uninstall.ps1" -ForegroundColor Gray
        $updateAvailable = $false
    } else {
        Write-Host "  本地版本: $localVersion → 更新到 $latestVersion" -ForegroundColor Yellow
    }
}
if (-not $updateAvailable) { return }

# 如果本地已有版本但不同，提示升级
if ($localVersion -and $localVersion -ne $latestVersion) {
    Write-Host "  建议使用升级脚本（保留配置与历史）: irm $GITEE_RAW_BASE/upgrade.ps1 | iex" -ForegroundColor Yellow
    Write-Host "  Gitee raw 不可用时的备用升级: irm $GITHUB_RAW_BASE/upgrade.ps1 | iex" -ForegroundColor Gray
}

# ── 2. 下载发布包 ──
$zipPath = "$env:TEMP\CLFCode-$latestVersion.zip"
Write-Host "  正在获取发布包: $latestVersion（优先来源: $versionSource）..." -ForegroundColor Gray
try {
    $packageInfo = Get-ClfReleasePackage -Version $latestVersion -PreferredSource $versionSource -ZipPath $zipPath
} catch {
    Write-Host "  ✗ $($_.Exception.Message)" -ForegroundColor Red
    Write-Host "  Gitee 发布页: https://gitee.com/$REPO_OWNER/$REPO_NAME/releases" -ForegroundColor Yellow
    Write-Host "  GitHub 发布页: https://github.com/$GITHUB_OWNER/$REPO_NAME/releases" -ForegroundColor Yellow
    Write-Host "  请稍后重试；也可从发布页手动下载 $latestVersion 的 win64.zip 并解压到: $INSTALL_DIR" -ForegroundColor Yellow
    throw
}
Write-Host "  下载来源: $($packageInfo.Label)（$($packageInfo.Via)）" -ForegroundColor Gray
Write-Host "  下载完成 ($([math]::Round((Get-Item $zipPath).Length / 1MB, 1)) MB)" -ForegroundColor Green

# ── 3. 安装（加固主线：探测 → 备份 → 改名 → 解压装新 → 恢复 → 删旧名 → 失败回滚） ──
Write-Host "  正在安装..." -ForegroundColor Gray
$backupRoot = $null
$oldDir     = $null
try {
    if (Test-Path -LiteralPath $INSTALL_DIR) {
        # S1：占用探测（先于备份与一切删除动作）
        Assert-ClfNotLocked
        # 保留用户数据：配置 / 会话历史 / 日志 / 崩溃转储（覆盖安装不丢数据）
        # GUID 唯一目录名：避免旧固定目录残留导致下次备份嵌套错乱
        $backupRoot = "$env:TEMP\CLFCode_backup_$([guid]::NewGuid().ToString('N'))"
        foreach ($rel in $DATA_DIRS) {
            $srcPath = Join-Path $INSTALL_DIR $rel
            if (Test-Path -LiteralPath $srcPath) {
                $dstPath = Join-Path $backupRoot $rel
                New-Item -ItemType Directory -Path (Split-Path $dstPath) -Force | Out-Null
                Copy-Item -Path $srcPath -Destination $dstPath -Recurse -Force
            }
        }
        Write-Host "  用户数据已备份（配置/会话历史/日志）" -ForegroundColor Gray
        # S2：改名后删（取代裸 Remove-Item——绝不半删在用目录）
        $oldDir = Move-ClfOldAside
    }

    # 解压到临时目录，再移动到目标位置（zip 内顶层是 CLFCode-vX.Y.Z/）
    $tempExtract = "$env:TEMP\CLFCode_extract"
    if (Test-Path -LiteralPath $tempExtract) { Remove-Item -Path $tempExtract -Recurse -Force }
    # Windows PowerShell 5.1 的 Expand-Archive 会对反斜杠条目误选三参数重载；
    # 直接用 .NET 二参数 API，兼容它与 PowerShell 7（目标目录刚清空）。
    [System.IO.Compression.ZipFile]::ExtractToDirectory($zipPath, $tempExtract)
    Remove-Item -Path $zipPath -Force

    # S3：安装 Move（目标不存在断言，防嵌套）
    Install-ClfData $tempExtract
    if (Test-Path -LiteralPath $tempExtract) { Remove-Item -Path $tempExtract -Recurse -Force }
    Write-Host "  解压完成" -ForegroundColor Green
    # 旧 config 恢复会覆盖同名新模板；趁现在先保住新包模板供稍后补缺。
    $configMigrationTemplate = Read-ClfConfigObject -Path "$INSTALL_DIR\config\agent_settings.json"

    # 恢复用户数据（配置 / 会话历史 / 日志 / 崩溃转储）
    if ($backupRoot -and (Test-Path -LiteralPath $backupRoot)) {
        foreach ($rel in $DATA_DIRS) {
            $srcPath = Join-Path $backupRoot $rel
            if (Test-Path -LiteralPath $srcPath) {
                $dstPath = Join-Path $INSTALL_DIR $rel
                New-Item -ItemType Directory -Path $dstPath -Force | Out-Null
                # 管道形式：空目录时无条目，不会触发通配符无匹配报错
                Get-ChildItem -Path $srcPath -Force | Copy-Item -Destination $dstPath -Recurse -Force
            }
        }
        Write-Host "  已恢复用户数据（配置/会话历史/日志）" -ForegroundColor Green
    }

    # 配置字段补齐：以新包模板只增缺失键；默认配置和已存在的 local 各自独立处理。
    Write-Host "  正在检查配置字段..." -ForegroundColor Gray
    if (-not $configMigrationTemplate.Ok) {
        Write-Host "  ⚠ 无法读取新版本配置模板，跳过配置字段补齐: $($configMigrationTemplate.Error)" -ForegroundColor Yellow
    } else {
        foreach ($configName in @("agent_settings.json", "agent_settings.local.json")) {
            $configPath = Join-Path $INSTALL_DIR "config\$configName"
            $configResult = Repair-ClfConfigFile -Template $configMigrationTemplate.Object -Path $configPath
            if ($configResult.Status -eq "NotFound" -and $configName -eq "agent_settings.local.json") { continue }
            if ($configResult.Status -eq "Updated") {
                Write-Host "    $configName`: 已补齐 $($configResult.Added.Count) 个缺失字段" -ForegroundColor Green
                Write-Host "      $($configResult.Added -join ', ')" -ForegroundColor Gray
            } elseif ($configResult.Status -eq "Unchanged") {
                Write-Host "    $configName`: 字段完整，无需修改" -ForegroundColor Gray
            } elseif ($configResult.Status -eq "Skipped") {
                Write-Host "    ⚠ $configName`: 跳过配置补齐（原文件未改动）" -ForegroundColor Yellow
            } else {
                Write-Host "    $configName`: 文件不存在，跳过" -ForegroundColor Gray
            }
            foreach ($configWarning in $configResult.Warnings) {
                Write-Host "      ⚠ $configName`: $configWarning" -ForegroundColor Yellow
            }
        }
    }

    # S4：备份清理在成功路径（迁移尝试结束后；失败路径保留救命副本，见 catch）
    if ($backupRoot -and (Test-Path -LiteralPath $backupRoot)) {
        Remove-Item -Path $backupRoot -Recurse -Force
    }

    # S2 尾段：新版本装好后才尽力删旧名
    if ($oldDir) { Remove-ClfOldBestEffort $oldDir }
} catch {
    # 回滚：装新未完成 → 旧目录改回原名（绝不留下半删残骸）
    if ($oldDir -and (Test-Path -LiteralPath $oldDir) -and -not (Test-Path -LiteralPath $INSTALL_DIR)) {
        Move-Item -Path $oldDir -Destination $INSTALL_DIR -ErrorAction SilentlyContinue
        Write-Host "  已回滚：原安装目录保持原样" -ForegroundColor Yellow
    }
    if ($backupRoot -and (Test-Path -LiteralPath $backupRoot)) {
        Write-Host "  备份保留于: $backupRoot（排查/恢复用，可手动删除）" -ForegroundColor Yellow
    }
    Write-Host "  ✗ 安装失败: $_" -ForegroundColor Red
    Write-Host "    提示：请勿在安装目录内启动终端后升级；若文件被占用请先关闭相关进程" -ForegroundColor Yellow
    throw
}

# ── 4. 添加到 PATH ──
if (-not $SKIP_PATH) {
    $currentPath = [Environment]::GetEnvironmentVariable("Path", "User")
    if ($currentPath -notlike "*$binDir*") {
        [Environment]::SetEnvironmentVariable("Path", "$currentPath;$binDir", "User")
        # 刷新当前会话的 PATH
        $env:Path = "$env:Path;$binDir"
        Write-Host "  已添加到用户 PATH" -ForegroundColor Green
    } else {
        Write-Host "  PATH 已存在，跳过" -ForegroundColor Gray
    }
}

# ── 5. 写入卸载脚本到安装目录（S6：Stop + 撞锁明确报错退出） ──
$uninstallScript = @'
# CLFCode 卸载脚本
$ErrorActionPreference = "Stop"
Write-Host "● CLFCode 卸载" -ForegroundColor Cyan
$installDir = if ($env:CLFCODE_TEST_INSTALL_DIR) { $env:CLFCODE_TEST_INSTALL_DIR }
              else { "$env:USERPROFILE\CLFCode" }
$binDir = "$installDir\bin\Release"

# 从 PATH 移除
$currentPath = [Environment]::GetEnvironmentVariable("Path", "User")
if ($currentPath -like "*$binDir*") {
    $newPath = ($currentPath -split ";" | Where-Object { $_ -ne $binDir }) -join ";"
    [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
    Write-Host "  已从 PATH 移除" -ForegroundColor Green
}

# 删除安装目录（改名后删：Directory.Move 原子 rename——文件被占用时
# rename 会被 Windows 拒绝，报错退出、零破坏，绝不半删）
if (Test-Path -LiteralPath $installDir) {
    $oldDir = "$installDir.old-$([guid]::NewGuid().ToString('N'))"
    try {
        [System.IO.Directory]::Move($installDir, $oldDir)
        Write-Host "  已移除: $installDir" -ForegroundColor Green
        try {
            Remove-Item -Path $oldDir -Recurse -Force
            Write-Host "  已清理全部文件" -ForegroundColor Green
        } catch {
            Write-Host "  ⚠ 部分文件被占用（如 doc\log\clf_agent.log），残余保留于: $oldDir" -ForegroundColor Yellow
            Write-Host "    关闭占用进程后，可手动删除该目录" -ForegroundColor Gray
        }
    } catch {
        Write-Host "  ✗ 卸载失败：安装目录中有文件被占用（请先退出正在运行的 CLFCode）" -ForegroundColor Red
        Write-Host "    目录保持原样: $installDir" -ForegroundColor Yellow
        exit 1
    }
}
Write-Host "● 卸载完成" -ForegroundColor Cyan
'@
$uninstallScript | Out-File -FilePath "$INSTALL_DIR\uninstall.ps1" -Encoding UTF8

# ── 6. 验证 ──
Write-Host ""
if (Test-Path "$binDir\CLFCode.exe") {
    Write-Host "✔ CLFCode $latestVersion 安装成功!" -ForegroundColor Green
    Write-Host ""
    Write-Host "  使用方法:" -ForegroundColor White
    Write-Host "    1. 打开终端，进入任意项目目录" -ForegroundColor Gray
    Write-Host "    2. 输入 CLFCode 启动" -ForegroundColor Gray
    Write-Host ""
    Write-Host "  卸载:" -ForegroundColor White
    Write-Host "    powershell $INSTALL_DIR\uninstall.ps1" -ForegroundColor Gray
    Write-Host ""
    Write-Host "  升级:" -ForegroundColor White
    Write-Host "    irm $GITEE_RAW_BASE/upgrade.ps1 | iex" -ForegroundColor Gray
    Write-Host "    GitHub 备用入口: irm $GITHUB_RAW_BASE/upgrade.ps1 | iex" -ForegroundColor Gray
} else {
    Write-Host "✗ 安装验证失败，请检查" -ForegroundColor Red
    throw "安装验证失败：未找到 $binDir\CLFCode.exe"
}

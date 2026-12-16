# CLFCode 升级脚本（薄壳，2026-09-22 S5；2026-12-16 增加 GitHub 安装器下载兜底）
# 用法: irm https://gitee.com/sherlock0923/CLFCode/raw/master/upgrade.ps1 | iex
# 备用（Gitee raw 不可用）: irm https://raw.githubusercontent.com/wjhwhs888/CLFCode/master/upgrade.ps1 | iex
#
# 保留用户配置，仅更新程序文件。
# 本薄壳只负责：已装检查 + 从 Gitee/GitHub 取得并验真 install.ps1 + 执行。
# 版本比较、发布包来源与校验、备份/回滚全部由安装器唯一实现，升级壳不再单独查询 VERSION。

$ErrorActionPreference = "Stop"

$REPO_OWNER = "sherlock0923"
$REPO_NAME  = "CLFCode"
$GITHUB_OWNER = "wjhwhs888"
$GITEE_RAW_BASE = "https://gitee.com/$REPO_OWNER/$REPO_NAME/raw/master"
$GITHUB_RAW_BASE = "https://raw.githubusercontent.com/$GITHUB_OWNER/$REPO_NAME/master"
$GITHUB_API_CONTENTS = "https://api.github.com/repos/$GITHUB_OWNER/$REPO_NAME/contents"
$INSTALL_DIR = if ($env:CLFCODE_TEST_INSTALL_DIR) { $env:CLFCODE_TEST_INSTALL_DIR }
               else { "$env:USERPROFILE\CLFCode" }

Write-Host "● CLFCode 升级程序" -ForegroundColor Cyan

# ── 检查是否已安装 ──
if (-not (Test-Path "$INSTALL_DIR\bin\Release\CLFCode.exe")) {
    Write-Host "  CLFCode 未安装，请先运行安装脚本:" -ForegroundColor Yellow
    Write-Host "  irm $GITEE_RAW_BASE/install.ps1 | iex" -ForegroundColor White
    Write-Host "  GitHub 备用入口: irm $GITHUB_RAW_BASE/install.ps1 | iex" -ForegroundColor White
    $global:LASTEXITCODE = 1
    return
}

# ── 取得安装器（Gitee 主，GitHub 兜底） ──
Write-Host "  正在获取安装程序（优先 Gitee，失败自动切换 GitHub）..." -ForegroundColor Gray
$tmp = Join-Path $env:TEMP "CLFCode-install-$([guid]::NewGuid().ToString('N')).ps1"
$tmpBom = "$tmp.bom.ps1"
try {
    $content = $null
    $sourceUsed = $null
    $utf8Strict = [System.Text.UTF8Encoding]::new($false, $true)

    if ($env:CLFCODE_TEST_INSTALL_URL -and (Test-Path -LiteralPath $env:CLFCODE_TEST_INSTALL_URL -PathType Leaf)) {
        # 测试钩子：本地文件副本（验证未推送改动用），不访问远端。
        Copy-Item -Path $env:CLFCODE_TEST_INSTALL_URL -Destination $tmp -Force
        $text = [System.IO.File]::ReadAllText($tmp, $utf8Strict)
        if ([string]::IsNullOrWhiteSpace($text) -or
            -not $text.TrimStart([char]0xFEFF).StartsWith('# CLFCode Windows 安装脚本', [System.StringComparison]::Ordinal) -or
            $text -notmatch '\$ErrorActionPreference\s*=\s*"Stop"') {
            throw "本地测试副本不是有效的 CLFCode 安装脚本"
        }
        $content = $text
        $sourceUsed = "本地测试副本"
    } else {
        $sources = @(
            [pscustomobject]@{ Name = "Gitee"; Label = "Gitee"; Kind = "Raw"; Url = "$GITEE_RAW_BASE/install.ps1" },
            [pscustomobject]@{
                Name = "GitHub"; Label = "GitHub 镜像"; Kind = "GitHubContents"
                Url = "$GITHUB_API_CONTENTS/install.ps1?ref=master"
                Headers = @{ "User-Agent" = "CLFCode-Installer"; "Accept" = "application/vnd.github+json" }
            }
        )
        $failures = New-Object System.Collections.ArrayList
        foreach ($source in $sources) {
            try {
                if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force }
                if ($source.Kind -eq "GitHubContents") {
                    # GitHub 内部回退走匿名 REST 文件接口；验证编码并严格解码，绝不把响应壳当脚本。
                    $payload = Invoke-RestMethod -Uri $source.Url -Headers $source.Headers -TimeoutSec 60
                    if ($null -eq $payload -or $payload.encoding -ne "base64" -or [string]::IsNullOrWhiteSpace([string]$payload.content)) {
                        throw "GitHub contents API 响应缺少 base64 脚本内容"
                    }
                    try {
                        $scriptBytes = [Convert]::FromBase64String((([string]$payload.content) -replace '\s', ''))
                        $text = $utf8Strict.GetString($scriptBytes)
                    } catch {
                        throw "GitHub contents API 脚本解码失败: $($_.Exception.Message)"
                    }
                } else {
                    Invoke-WebRequest -Uri $source.Url -OutFile $tmp -TimeoutSec 60
                    $text = [System.IO.File]::ReadAllText($tmp, $utf8Strict)
                }
                if ([string]::IsNullOrWhiteSpace($text)) { throw "下载内容为空" }
                $normalized = $text.TrimStart([char]0xFEFF)
                if (-not $normalized.StartsWith('# CLFCode Windows 安装脚本', [System.StringComparison]::Ordinal)) {
                    throw "下载内容不是 CLFCode 安装脚本（可能是登录/拦截页）"
                }
                if ($normalized -notmatch '\$ErrorActionPreference\s*=\s*"Stop"') {
                    throw "安装脚本缺少预期结构标记"
                }
                if ($failures.Count -gt 0) {
                    Write-Host "  已改用 GitHub 镜像安装脚本" -ForegroundColor Yellow
                }
                $content = $normalized
                $sourceUsed = $source.Label
                break
            } catch {
                $msg = [string]$_.Exception.Message
                $msg = ($msg -replace '\s+', ' ').Trim()
                if ($msg.Length -gt 240) { $msg = $msg.Substring(0, 240) + '...' }
                [void]$failures.Add("$($source.Label): $msg")
                Write-Host "  ⚠ $($source.Label) 获取安装脚本失败: $msg" -ForegroundColor Yellow
                if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue }
            }
        }
        if (-not $content) {
            throw "无法获取安装脚本（已尝试 Gitee、GitHub）：$($failures -join '；')"
        }
    }

    Write-Host "  安装脚本来源: $sourceUsed" -ForegroundColor Gray
    [System.IO.File]::WriteAllText($tmpBom, $content, [System.Text.UTF8Encoding]::new($true))
    & $tmpBom
    # 官方入口是 irm ... | iex：脚本在当前会话作用域执行，不能再 exit（会关闭用户
    # 整个 PowerShell 会话/终端窗口，看起来像“脚本崩溃”）。成功直接返回；安装器
    # 的失败以 throw 抛出，由本壳 catch 统一展示。$LASTEXITCODE 仅作可检查状态。
    $global:LASTEXITCODE = 0
    return
} catch {
    Write-Host "  ✗ $($_.Exception.Message)" -ForegroundColor Red
    $global:LASTEXITCODE = 1
    return
} finally {
    Remove-Item -Path $tmp -Force -ErrorAction SilentlyContinue
    Remove-Item -Path $tmpBom -Force -ErrorAction SilentlyContinue
}

# 安装/升级脚本 GitHub 兜底验证报告

- **日期**：2026-12-16
- **结论**：**PASS（本地交付范围）**。约定 Gitee 为主、GitHub 为备用；Windows PowerShell 5.1 与 PowerShell 7.7.1 的确定性矩阵各 31/31 PASS。两宿主真实网络隔离验证的 Gitee 直装与强制 GitHub 回退均成功得到 `v0.11.0`（`--version` exit 0）。真实用户安装目录、用户 PATH、C++ 代码、VERSION、发布 zip、thirdparty 均未改。
- **计划依据**：已批准分析/设计/测试（同主题三份文档）。实现中两次经用户明确批准的补充：① Windows PowerShell 5.1 官方 ZIP 解压兼容；② GitHub 内部回退从 raw 改为匿名 REST API。两次修订正文均在对应计划中记录。

## 一、实现范围

- `install.ps1`：Gitee raw `VERSION` → GitHub `releases/latest.tag_name`；发布包按最近版本来源优先，来源内直链→`releases/tags/<version>` API。只取精确资产名，只接受可读 ZIP 内含精确版本目录、VERSION 文本与非空 exe。失败候选清理，双端错误汇总。正常路径 PII/数据逻辑未改。
- `upgrade.ps1`：不再单独查询版本；只取并验真安装器。Gitee raw → GitHub contents API（`encoding=base64`、严格解码、脚本标头验真、BOM 副本执行、退出码传播、临时文件清理）。版本/安装/回滚仍只在安装器实现。
- `install.ps1` 解压一行：原 `Expand-Archive` 改为 `[IO.Compression.ZipFile]::ExtractToDirectory($zipPath,$tempExtract)`，修复原始脚本在 Windows PowerShell 5.1 对官方反斜杠条目 ZIP 的既有失败；备份/恢复/回滚与布局未改。
- `README.md`、`release.ps1` 生成说明：保留 Gitee 默认命令，增加 GitHub 镜像备用入口与内部 API 说明。
- 新测试工具：`tools/qa_installer_fallback.ps1`、`tools/qa_installer_http_fixture.py`。本地回环服务可注入状态码/延迟/软拦截 HTML/坏包/base64 内容；生产脚本无下载地址覆盖后门，测试只在临时副本替换集中 URL 常量。

## 二、确定性验证（两种宿主分别全量运行）

命令：

```powershell
pwsh.exe -NoProfile -File .\tools\qa_installer_fallback.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\qa_installer_fallback.ps1
```

| 宿主 | 结果 | 断言数 | 耗时 | 进程退出 |
|---|---|---:|---:|---:|
| PowerShell 7.7.1 (Core) | **31/31 PASS** | 269 | 37.11s | 0 |
| Windows PowerShell 5.1.26100.10248 (Desktop) | **31/31 PASS** | 269 | 36.10s | 0 |

两轮末尾均 `PASS REAL-ISOLATION`：真实 `%USERPROFILE%\CLFCode` 的版本/exe SHA-256 与用户 PATH 前后不变；测试临时根清除。夹具端口文件改原子替换后多次全量无抖动。

覆盖：

- **ST-01..04**：UTF-8 无 BOM/LF/无顶层 param、双宿主语法；Gitee/GitHub 常量与匿名无 token；README 与发布模板命令；release 解析。
- **IN-01..17**：Gitee 全健康（仅两次请求）；已最新不下载；空/非法/HTML 版本；403 与真实 10 秒超时回退；来源优先；Gitee API 内备用；Gitee 元数据+GitHub 同版，不被镜像较新 tag 带偏；200 HTML、截断/空/缺 exe/错 VERSION/错目录 ZIP 拒绝；API 错名/HTML 资产；GitHub API 备用及显式头；反向来源次序；双端版本失败、四资产候选全败无副作用；解压锁定失败原回滚且保留一份救命备份；输出不含诱饵秘密、夹具退出端口释放；反斜杠条目官方形态 ZIP 两宿主成功。
- **UP-01..10**：未安装拒绝；已最新仅 Gitee 安装器一次+Gitee VERSION 一次（不再重复预查询）；正常升级保留 config 本地配置、history/log/debug 哨兵及新默认文件；**全 Gitee 断网时外层升级壳取 GitHub contents、内层安装器走 GitHub latest/tag/直链并保留数据**；软 HTML/空/错标头不执行；双脚本失败零改动；内层非零穿透壳；既有本地 override；两镜像入口文本一致；六种 contents 异常（缺 content、非 base64、非法 base64、非法 UTF-8、非安装脚本、HTML 200）均拒绝且不执行/不改旧安装/清理临时。

## 三、真实网络与基线对照

### 3.1 双端只读探测

- Gitee raw `install.ps1`/`upgrade.ps1`/`VERSION`：跟随重定向后 HTTP 200（当时返回旧 master 13,733/3,110 字节，待推送后更新）。
- GitHub raw 同三项 HTTP 200（旧 master，内容一致）；本机多次 PowerShell HTTP 实测 raw 抖动，见下。
- Gitee 与 GitHub `v0.11.0` 发布 ZIP 均完整下载 4,379,512 字节，SHA-256 同为 `66be584d5590620a9f91b0abd4b2fe008245dbd78aaca4e8d2904ad9ede45eed`。Gitee/GitHub tag API 均 200。

### 3.2 Windows PowerShell 5.1 既有解压缺陷（已修并复验）

- 首次真实隔离安装：新脚本在 PS7 成功；PS5.1 下载校验后原 `Expand-Archive` 报“找不到 ExtractToDirectory 重载，参数计数为 3”。
- 用 `git show HEAD:install.ps1` 改动前原文在同机同宿主同官方 ZIP 对照：**同样失败**，故非兜底回归。.NET Framework 仅暴露二参数 `ExtractToDirectory(ZipArchive,String)`；官方 ZIP 条目为反斜杠，PS5.1 `Expand-Archive` 选错三参数重载。隔离诊断二参数直接解压成功。
- 经批准最小替换后，PS5.1 真实 Gitee 隔离安装成功输出 `v0.11.0` exit0；新增 IN-17 在两宿主通过。

### 3.3 GitHub raw 抖动与 API 修订

- PS7：raw VERSION 一次 0.53s 成功，raw install.ps1 一次 20s 超时；GitHub API 稳定。
- PS5.1：raw VERSION 10s 超时；放宽 30s 曾 22.13s 成功，随后三次 30s 均超时。与此同时 `releases/latest` 与 `contents/install.ps1` 在 PS5.1/7.7.1 多轮均约 0.12–1s 成功，返回脚本解码后 13,733 字节、SHA-256 与 master 一致。GitHub release ZIP 直链 PS5.1 实测 4.8s 成功且摘要正确。
- 经批准将内部 GitHub 版本/脚本获取改为匿名 REST；确定性矩阵迁移并新增 UP-10，两宿主再次 31/31。正常 Gitee 主路径不调用 GitHub API；GitHub 匿名 core 限额观察到 60/小时。

### 3.4 修订后最终真实隔离结果

临时副本只把 Gitee URL 常量指向不可达环回端口，GitHub 保持真实生产端点；两宿主分别执行当前 `install.ps1`。每次目标/ TEMP 独立，结束后实际删除隔离目录。

| 宿主 | 路径 | 安装器退出 | 用时 | 隔离 exe `--version` | 隔离 TEMP 残留 |
|---|---|---:|---:|---|---:|
| PowerShell 7.7.1 | Gitee 主路径 | 0 | 7.41s | `v0.11.0` exit0 | 0 |
| PowerShell 7.7.1 | 强制 GitHub 回退（真实 API latest + release 直链） | 0 | 6.42s | `v0.11.0` exit0 | 0 |
| Windows PowerShell 5.1 | Gitee 主路径 | 0 | 3.16s | `v0.11.0` exit0 | 0 |
| Windows PowerShell 5.1 | 强制 GitHub 回退（真实 API latest + release 直链） | 0 | 6.52s | `v0.11.0` exit0 | 0 |

真实用户安装仍为 `v0.11.0`，exe SHA-256 `E8AED15CE7068465D9B25E9F1FFA1D96B8C057138D80CA13F0A6699394AA6BA1`；所有诊断/验证临时目录与自有夹具进程已清理。

## 四、推送后公开入口与真升级补证

- 本地提交 `b3c037e8229315820feb785710a2b6670bf3e6dd`；仅 `git push origin master` 到 Gitee。推送后 `git ls-remote origin refs/heads/master`、`git ls-remote github refs/heads/master` 均为该提交（GitHub 自动同步，未手动推 GitHub）。
- 推送后公开 Gitee raw：`install.ps1` HTTP 200、23,181 字节、SHA-256 `470d41f42eead4c3ebc1765640b930a566d2dd2903bc187a8f971a13882c793b`；`upgrade.ps1` HTTP 200、6,441 字节、SHA-256 `fcea864142419c39cfc1a8b6878462474eb9dbe9c5b605e12d24f4d9cd7629d5`；均与本地工作脚本一致。GitHub raw 由 curl 多轮重试取到的两文件哈希同样与本地一致，但主机上仍出现偶发超时/重置，进一步印证内部回退不依赖 raw。
- **真实升级全链回退**：以当前生产 `upgrade.ps1` 的临时副本仅把 Gitee raw 指向不可达环回；GitHub API/Release 保持真实生产端点。隔离安装目录放旧 `VERSION=v0.10.1`、假旧 exe、配置与历史哨兵。两宿主分别执行：

| 宿主 | 升级壳退出 | 用时 | 最终 VERSION / exe `--version` | 官方 exe SHA-256 | 配置/历史哨兵 | TEMP 残留 |
|---|---:|---:|---|---|---:|---:|
| PowerShell 7.7.1 | 0 | 7.23s | v0.11.0 / v0.11.0 exit0 | 匹配官方包 | 均保留 | 0 |
| Windows PowerShell 5.1 | 0 | 6.34s | v0.11.0 / v0.11.0 exit0 | 匹配官方包 | 均保留 | 0 |

  这条真实链路实际经过：Gitee raw 安装器失败 → GitHub contents API 返回新安装器（base64 解码/标头验真）→ 执行安装器 → Gitee VERSION 失败 → GitHub `releases/latest` → GitHub Release 官方 ZIP → 校验/解压/替换/恢复哨兵。最终隔离 exe SHA-256 为 `E8AED15CE7068465D9B25E9F1FFA1D96B8C057138D80CA13F0A6699394AA6BA1`，用完删除隔离目录；真实用户安装仍为 `v0.11.0`，未修改。

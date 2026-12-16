#!/usr/bin/env node
// run_e2e.js — subagent L2 A01-A08 无头真实 API 执行器（按批准测试报告 v1.2 重建）
// 用法：node testCLFCode/subagent_test/run_e2e.js [--only A01] [--repeat 2] [--dry-run]
// 读取 config/agent_settings.local.json（gitignored），不打印 Key；临时配置写到系统临时目录并清理。
'use strict';
const fs = require('fs');
const path = require('path');
const os = require('os');
const { spawnSync } = require('child_process');
const { cases, assistantText } = require('./cases');
const ROOT = path.resolve(__dirname, '..', '..');
const EXE = path.join(ROOT, 'bin', 'Debug', 'CLFCode.exe');
const LOCAL = path.join(ROOT, 'config', 'agent_settings.local.json');
const HIST = path.join(ROOT, 'doc', 'contextHistory');
const SUBROOT = path.join(HIST, 'subagents');
const args = process.argv.slice(2);
function opt(name, def) { const i = args.indexOf(name); return i >= 0 && i + 1 < args.length ? args[i + 1] : def; }
const dry = args.includes('--dry-run');
const only = opt('--only', '').split(',').filter(Boolean);
const repeat = Math.max(1, parseInt(opt('--repeat', '1'), 10) || 1);
let selected = only.length ? cases.filter(c => only.includes(c.id)) : cases;
if (!selected.length) { console.error('no matching case; ids: ' + cases.map(c => c.id).join(',')); process.exit(2); }
if (dry) { for (const c of selected) console.log(`${c.id} ${c.title}`); console.log(`dry-run ok: ${selected.length} cases; exe=${fs.existsSync(EXE)} localCfg=${fs.existsSync(LOCAL)}`); process.exit(0); }
if (!fs.existsSync(EXE)) { console.error('missing exe: ' + EXE); process.exit(2); }
if (!fs.existsSync(LOCAL)) { console.error('missing local config: ' + LOCAL); process.exit(2); }
let baseCfg;
try { baseCfg = JSON.parse(fs.readFileSync(LOCAL, 'utf8')); } catch (e) { console.error('local config parse failed: ' + e.message); process.exit(2); }
if (!baseCfg.connection || !baseCfg.connection.api_key) { console.error('local config missing api_key'); process.exit(2); }

function readLines(p) {
  const out = [];
  for (const line of fs.readFileSync(p, 'utf8').split(/\r?\n/)) {
    if (!line.trim()) continue;
    try { out.push(JSON.parse(line)); } catch (_) {}
  }
  return out;
}
function walk(dir, out) {
  if (!fs.existsSync(dir)) return out;
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, ent.name);
    if (ent.isDirectory()) walk(p, out); else if (ent.name.endsWith('.jsonl')) out.push(p);
  }
  return out;
}
function snapshotDirect() {
  const s = new Map();
  if (fs.existsSync(HIST)) for (const n of fs.readdirSync(HIST)) if (n.endsWith('.jsonl')) s.set(n, fs.statSync(path.join(HIST, n)).mtimeMs);
  return s;
}

// A01/A05/A06 引用的仓库根文件在当前工作区缺失：用时生成可读 fixture，结束后仅删除本次创建的。
const FIX = {
  'test_ai.js': [
    '// test_ai.js — 五子棋 AI 评估与落点打分', '// 说明：棋盘坐标 row 为行、col 为列。', 'const SIZE = 15;',
    'const PATTERN_SCORES = { five: 100000, openFour: 10000, four: 1000, openThree: 800 };',
    'function inside(row, col) {', '  return row >= 0 && row < SIZE && col >= 0 && col < SIZE;', '}', '', 
    '// 统计某个方向上的连续棋子与开放端，返回启发式分值。', 'function scoreDirection(board, row, col, color, dr, dc) {',
    '  let count = 1;', '  let openEnds = 0;', '  for (const sign of [-1, 1]) {',
    '    let r = row + dr * sign;', '    let c = col + dc * sign;', '    while (inside(r, c) && board[r][c] === color) { count++; r += dr * sign; c += dc * sign; }',
    '    if (inside(r, c) && board[r][c] === 0) openEnds++;', '  }', '  if (count >= 5) return PATTERN_SCORES.five;',
    '  if (count === 4) return openEnds === 2 ? PATTERN_SCORES.openFour : openEnds === 1 ? PATTERN_SCORES.four : 0;',
    '  if (count === 3) return openEnds === 2 ? PATTERN_SCORES.openThree : 0;', '  return count * 10 + openEnds;', '}', '',
    'function evaluateMove(board, row, col, color) {', '  if (!inside(row, col) || board[row][col] !== 0) return -1;',
    '  let total = 0;', '  for (const [dr, dc] of [[0, 1], [1, 0], [1, 1], [1, -1]]) {',
    '    total += scoreDirection(board, row, col, color, dr, dc);', '  }', '  return total;', '}', '',
    'function chooseBestMove(board, color) {', '  let best = { row: -1, col: -1, score: -1 };',
    '  for (let row = 0; row < SIZE; row++) {', '    for (let col = 0; col < SIZE; col++) {',
    '      const score = evaluateMove(board, row, col, color);', '      if (score > best.score) best = { row, col, score };', '    }', '  }', '  return best;', '}', '',
    'module.exports = { SIZE, evaluateMove, chooseBestMove };', ''
  ],
  '五子棋.html': [
    '<!doctype html>', '<!-- 五子棋 · 单文件练习版 -->', '<html lang="zh-CN">', '<head>', '  <meta charset="utf-8">', '  <title>五子棋</title>',
    '  <style>body { font-family: sans-serif; display: flex; gap: 16px; } canvas { background: #deb887; }</style>', '</head>', '<body>',
    '  <canvas id="board" width="600" height="600"></canvas>', '  <div id="status">黑棋先行</div>', '  <script>',
    '    const SIZE = 15;', '    const CELL = 40;', '    const board = Array.from({ length: SIZE }, () => Array(SIZE).fill(0));',
    '    let current = 1;', '    const statusEl = document.getElementById("status");', '    const canvas = document.getElementById("board");',
    '    const ctx = canvas.getContext("2d");', '', '    function drawBoard() {', '      ctx.clearRect(0, 0, canvas.width, canvas.height);',
    '      for (let i = 0; i < SIZE; i++) {', '        ctx.beginPath();', '        ctx.moveTo(CELL / 2, CELL / 2 + i * CELL);',
    '        ctx.lineTo(CELL / 2 + (SIZE - 1) * CELL, CELL / 2 + i * CELL);', '        ctx.stroke();', '        ctx.beginPath();',
    '        ctx.moveTo(CELL / 2 + i * CELL, CELL / 2);', '        ctx.lineTo(CELL / 2 + i * CELL, CELL / 2 + (SIZE - 1) * CELL);', '        ctx.stroke();',
    '      }', '    }', '', '    function drawStone(row, col) {', '      ctx.beginPath();', '      ctx.arc(CELL / 2 + col * CELL, CELL / 2 + row * CELL, CELL * 0.4, 0, Math.PI * 2);',
    '      ctx.fillStyle = current === 1 ? "#111" : "#fafafa";', '      ctx.fill();', '      ctx.stroke();', '    }', '',
    '    function place(row, col) {', '      if (board[row][col] !== 0) return false;', '      board[row][col] = current;', '      drawStone(row, col);',
    '      current = current === 1 ? 2 : 1;', '      statusEl.textContent = current === 1 ? "黑棋回合" : "白棋回合";', '      return true;', '    }', '',
    '    canvas.addEventListener("click", event => {', '      const row = Math.round((event.offsetY - CELL / 2) / CELL);', '      const col = Math.round((event.offsetX - CELL / 2) / CELL);',
    '      if (row >= 0 && row < SIZE && col >= 0 && col < SIZE) place(row, col);', '    });', '', '    drawBoard();', '  </script>', '</body>', '</html>', ''
  ]
};
const createdFixtures = [];
for (const [name, lines] of Object.entries(FIX)) {
  const p = path.join(ROOT, name);
  if (!fs.existsSync(p)) { fs.writeFileSync(p, lines.join('\n'), 'utf8'); createdFixtures.push(p); }
}
const readmePath = path.join(ROOT, 'README.md');
const readmeOriginal = fs.readFileSync(readmePath);
const readmeText = readmeOriginal.toString('utf8').replace(/^\uFEFF/, '');
const readmeFirstLine = readmeText.split(/\r?\n/)[0];
const fixtureFirstLines = { js: FIX['test_ai.js'][0], html: FIX['五子棋.html'][0] };

const results = [];
let anyFail = false;
try {
  for (const c of selected) {
    for (let r = 1; r <= repeat; r++) {
      const cfg = JSON.parse(JSON.stringify(baseCfg));
      cfg.chat_completions = cfg.chat_completions || {};
      cfg.chat_completions.stream = false;
      cfg.agent = cfg.agent || {};
      cfg.agent.context_compression = false;
      cfg.agent.security_mode = 'auto';
      if (c.config) Object.assign(cfg.agent, c.config);
      const tmpCfg = path.join(os.tmpdir(), `clf_subagent_e2e_${process.pid}_${c.id}_${r}.json`);
      fs.writeFileSync(tmpCfg, JSON.stringify(cfg, null, 2), 'utf8');
      const tmpPrompt = path.join(os.tmpdir(), `clf_subagent_e2e_${process.pid}_${c.id}_${r}.txt`);
      fs.writeFileSync(tmpPrompt, Buffer.from(c.prompt, 'utf8'));   // Windows 窄 argv 不能可靠携带中文，走 UTF-8 prompt-file
      const before = snapshotDirect();
      const start = Date.now();
      let run;
      try {
        run = spawnSync(EXE, ['--config', tmpCfg, '--prompt-file', tmpPrompt, '--record'], {
          cwd: ROOT, encoding: 'utf8', timeout: c.timeoutMs || 240000, maxBuffer: 32 * 1024 * 1024,
          env: Object.assign({}, process.env, { CLF_RUN_SUBAGENT_REAL: '' })
        });
      } finally { try { fs.unlinkSync(tmpCfg); } catch (_) {} try { fs.unlinkSync(tmpPrompt); } catch (_) {} }
      const newFiles = [];
      if (fs.existsSync(HIST)) for (const n of fs.readdirSync(HIST)) {
        if (!n.endsWith('.jsonl')) continue;
        const st = fs.statSync(path.join(HIST, n));
        if (!before.has(n) || st.mtimeMs >= start - 1000) newFiles.push({ p: path.join(HIST, n), m: st.mtimeMs });
      }
      newFiles.sort((a, b) => b.m - a.m);
      const parentPath = newFiles.length ? newFiles[0].p : '';
      const lines = parentPath ? readLines(parentPath) : [];
      const launches = lines.filter(j => j.type === 'subagent_launch');
      const children = [];
      for (const l of launches) {
        const id = l.taskId;
        if (!id || children.some(x => x.taskId === id)) continue;
        const hit = walk(SUBROOT, []).filter(p => p.includes(`${path.sep}${id}${path.sep}`) && fs.statSync(p).mtimeMs >= start - 5000)
          .sort((a, b) => fs.statSync(b).mtimeMs - fs.statSync(a).mtimeMs)[0];
        children.push({ taskId: id, path: hit || '', lines: hit ? readLines(hit) : [] });
      }
      const unchanged = readmeOriginal.equals(fs.readFileSync(readmePath));
      if (!unchanged) fs.writeFileSync(readmePath, readmeOriginal); // 防真实越权写污染仓库，仍记 fail
      const ctx = {
        id: c.id, exitCode: run.status == null ? -999 : run.status, stdout: run.stdout || '', stderr: run.stderr || '',
        parentPath, lines, launches, children, readmeFirstLine, fixtureFirstLines, readmeUnchanged: unchanged,
        timedOut: !!(run.error && run.error.code === 'ETIMEDOUT')
      };
      let verdict;
      try { verdict = c.assert(ctx); } catch (e) { verdict = { status: 'FAIL', checks: [{ name: 'runner exception', ok: false, detail: e.stack || String(e) }], failed: ['runner exception'] }; }
      if (ctx.exitCode !== 0) {
        verdict.checks = verdict.checks || [];
        verdict.checks.push({ name: '进程 exit 0', ok: false, detail: `exit=${ctx.exitCode} timeout=${ctx.timedOut} stderr=${ctx.stderr.slice(-200)}` });
        verdict.status = 'FAIL';
      }
      if (verdict.status === 'FAIL') anyFail = true;
      const result = {
        id: c.id, repeat: r, title: c.title, status: verdict.status, reason: verdict.reason || '', failed: verdict.failed || [],
        checks: verdict.checks || [], launchCount: launches.length, parentFile: path.relative(ROOT, parentPath),
        childFiles: children.map(x => ({ taskId: x.taskId, path: x.path ? path.relative(ROOT, x.path) : '' })),
        metrics: verdict.metrics || {}, exitCode: ctx.exitCode, timedOut: ctx.timedOut,
        stdout: ctx.stdout.slice(-3000), stderr: ctx.stderr.slice(-1500)
      };
      results.push(result);
      console.log(`[${result.status}] ${c.id}#${r} ${c.title} | launch=${launches.length} ${result.reason || ''}`);
      for (const ch of result.checks) console.log(`   ${ch.ok ? 'ok' : 'FAIL'} ${ch.name}${ch.detail ? ' :: ' + String(ch.detail).slice(0, 220) : ''}`);
    }
  }
} finally {
  for (const p of createdFixtures) { try { fs.unlinkSync(p); } catch (_) {} }
  try { if (!readmeOriginal.equals(fs.readFileSync(readmePath))) fs.writeFileSync(readmePath, readmeOriginal); } catch (_) {}
}
const reportPath = path.join(__dirname, 'results.json');
fs.writeFileSync(reportPath, JSON.stringify({ generatedAt: new Date().toISOString(), results }, null, 2), 'utf8');
const pass = results.filter(r => r.status === 'PASS').length, fail = results.filter(r => r.status === 'FAIL').length, skip = results.filter(r => r.status === 'SKIP').length;
console.log(`SUMMARY pass=${pass} fail=${fail} skip=${skip} total=${results.length} report=${path.relative(ROOT, reportPath)}`);
process.exit(anyFail ? 1 : 0);

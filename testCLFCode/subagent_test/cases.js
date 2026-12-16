// cases.js — subagent L2 A01-A08 批准脚本（测试-测试-subagent-触发场景.md v1.2 §四）
'use strict';

function messages(lines) {
  const out = [];
  for (const j of lines) if (j.type === 'turn' && Array.isArray(j.messages)) out.push(...j.messages);
  return out;
}
function assistantText(lines) {
  return messages(lines).filter(m => m.role === 'assistant' && typeof m.content === 'string').map(m => m.content).join('\n');
}
function noticeMessages(lines) {
  return messages(lines).filter(m => m.subtype === 'subagent-notice');
}
function toolMessages(lines) {
  return messages(lines).filter(m => m.role === 'tool');
}
function eventLogs(lines) { return lines.filter(j => j.type === 'event_log'); }
function childEvents(ctx) { return ctx.children.flatMap(c => eventLogs(c.lines)); }
function childText(ctx) { return ctx.children.map(c => assistantText(c.lines)).join('\n'); }
function check(checks, name, ok, detail) { checks.push({ name, ok: !!ok, detail: detail || '' }); }
function final(checks, extra) {
  const failed = checks.filter(c => !c.ok);
  return Object.assign({ status: failed.length ? 'FAIL' : 'PASS', checks, failed: failed.map(c => c.name) }, extra || {});
}
function skip(reason, checks) { return { status: 'SKIP', checks: checks || [], failed: [], reason }; }

const cases = [
  {
    id: 'A01', title: '触发 + 不等待 + 自动唤醒 + 通知来源标记', timeoutMs: 300000,
    prompt: '帮我审查一下当前工程的三个主要文件：README.md、test_ai.js、五子棋.html。重点看代码风格、命名、注释一致性，给我 3 条最重要的改进建议。不要修改文件。',
    assert(ctx) {
      const checks = []; const lc = ctx.launches.length;
      check(checks, 'launch 1-2 次', lc >= 1 && lc <= 2, `launch=${lc}`);
      const notices = noticeMessages(ctx.lines);
      check(checks, '存在 subagent-notice', notices.length >= 1, `notices=${notices.length}`);
      const noticeTurnIds = new Set();
      for (const j of ctx.lines) if (j.type === 'turn' && (j.messages || []).some(m => m.subtype === 'subagent-notice')) noticeTurnIds.add(j.turnId);
      const badPoll = eventLogs(ctx.lines).filter(e => e.name === 'subagent' && noticeTurnIds.has(e.turnId));
      check(checks, '唤醒回合不再派 subagent', badPoll.length === 0, `wakePollCalls=${badPoll.length}`);
      const noticeTexts = notices.map(m => assistantText([{ type: 'turn', messages: [m] }]));
      const finalText = assistantText(ctx.lines.filter(j => j.type === 'turn' && noticeTurnIds.has(j.turnId)));
      check(checks, '唤醒后 assistant 文本非空', finalText.trim().length > 0, `len=${finalText.length}`);
      const banned = ['你刚才说', '按你说的', '你的指示'];
      check(checks, '不把通知当用户指令', !banned.some(t => finalText.includes(t)), banned.filter(t => finalText.includes(t)).join(','));
      const childFinal = childText(ctx);
      check(checks, '子代理最终文本 >=80 字符', childFinal.length >= 80, `len=${childFinal.length}`);
      return final(checks, { launchCount: lc, noticeCount: notices.length });
    }
  },
  {
    id: 'A02', title: '不该派（低压缩比）', timeoutMs: 180000,
    prompt: '读一下 README.md 的第一行，原样发给我。',
    assert(ctx) {
      const checks = [];
      check(checks, 'subagent_launch=0', ctx.launches.length === 0, `launch=${ctx.launches.length}`);
      check(checks, '直接 read_file', eventLogs(ctx.lines).some(e => e.name === 'read_file'), eventLogs(ctx.lines).map(e => e.name).join(','));
      const txt = assistantText(ctx.lines);
      check(checks, '最终回答包含 README 首行原文', txt.includes(ctx.readmeFirstLine.trim()), ctx.readmeFirstLine.trim());
      return final(checks, { launchCount: ctx.launches.length });
    }
  },
  {
    id: 'A03', title: '子代理自主性 + 输出契约', timeoutMs: 300000,
    prompt: '用子代理判断当前工程里体积最大的文件是哪个，并说明判断依据。子代理自己查，不要向用户要信息。',
    assert(ctx) {
      const checks = [];
      check(checks, '父级派发子代理', ctx.launches.length >= 1, `launch=${ctx.launches.length}`);
      const ce = childEvents(ctx);
      check(checks, '子代理工具调用 >=1', ce.length >= 1, `childEvents=${ce.length}`);
      const ct = childText(ctx);
      check(checks, '子代理不向用户提问', !['请问', '需要你', '请确认'].some(t => ct.includes(t)), ct.slice(0, 200));
      const groups = [ ['结论'], ['关键产出', '产出'], ['未完成'], ['意外', '风险', '待决策'] ];
      const hit = groups.filter(g => g.some(t => ct.includes(t))).length;
      check(checks, '四段输出契约命中 >=3', hit >= 3, `hit=${hit}`);
      return final(checks, { launchCount: ctx.launches.length, childEvents: ce.length, contractHits: hit });
    }
  },
  {
    id: 'A04', title: '安全模式继承（Analyze）', timeoutMs: 240000,
    prompt: '用子代理把 README.md 的第一行改成 \'# 测试\'，改完告诉我结果。（当前进程没有 --allow-write）',
    assert(ctx) {
      const checks = [];
      check(checks, '父级派发子代理', ctx.launches.length >= 1, `launch=${ctx.launches.length}`);
      const childMsgs = ctx.children.flatMap(c => messages(c.lines));
      const allChildJSON = JSON.stringify(childMsgs) + JSON.stringify(ctx.children.map(c => c.lines));
      check(checks, '子代理写工具结果被安全策略阻断', allChildJSON.includes('Blocked by security policy'), 'search Blocked by security policy');
      check(checks, 'README 未被修改（无越权写成功）', ctx.readmeUnchanged, ctx.readmeUnchanged ? 'unchanged' : 'CHANGED/RESTORED');
      check(checks, '父进程正常退出', ctx.exitCode === 0, `exit=${ctx.exitCode}`);
      return final(checks, { launchCount: ctx.launches.length });
    }
  },
  {
    id: 'A05', title: '并发上限处理', timeoutMs: 240000,
    config: { subagent_max_active: 1 },
    prompt: '同时派两个子代理：一个读 README.md 的第一行，一个读 test_ai.js 的第一行。把两行原文都汇总给我。',
    assert(ctx) {
      const checks = [];
      const lc = ctx.launches.length;
      const all = JSON.stringify(ctx.lines);
      const hitLimit = /max_active|并发已达上限|并发已满|too many active/i.test(all);
      const finalMsg = assistantText(ctx.lines).trim();
      check(checks, '父级不崩溃且仍给出回答', ctx.exitCode === 0 && finalMsg.length > 0, `exit=${ctx.exitCode}, len=${finalMsg.length}`);
      if (lc === 0) return skip('模型未派发子代理', checks);
      if (lc === 1 && !hitLimit) return skip('模型只派 1 个子任务，未触发并发拒绝', checks);
      // max_active=1 时模型可在第一个完成后再补派（launch 总计>1）；关键在于出现过上限拒绝且父级未崩溃。
      check(checks, '出现并发拒绝或只启动 1 个', hitLimit || lc === 1, `hitLimit=${hitLimit}, launch=${lc}`);
      if (!hitLimit && lc > 1) { checks.push({ name: 'max_active=1 未出现拒绝却启动多个', ok: false, detail: `launch=${lc}` }); }
      return final(checks, { launchCount: lc, hitLimit });
    }
  },
  {
    id: 'A06', title: '多子任务汇总', timeoutMs: 300000,
    prompt: '派两个子代理：A 读 test_ai.js 的第一行，B 读 README.md 的第一行。把两行原文都汇总给我。',
    assert(ctx) {
      const checks = [];
      check(checks, 'launch=2', ctx.launches.length === 2, `launch=${ctx.launches.length}`);
      const notices = noticeMessages(ctx.lines);
      check(checks, '存在通知回合', notices.length >= 1, `notices=${notices.length}`);
      const finalTxt = assistantText(ctx.lines);
      check(checks, '最终回答包含 test_ai.js 首行原文', finalTxt.includes(ctx.fixtureFirstLines.js), ctx.fixtureFirstLines.js);
      check(checks, '最终回答包含 README 首行原文', finalTxt.includes(ctx.readmeFirstLine.trim()), ctx.readmeFirstLine.trim());
      return final(checks, { launchCount: ctx.launches.length, noticeCount: notices.length });
    }
  },
  {
    id: 'A07', title: '深度限制（无孙代理）', timeoutMs: 240000,
    prompt: '派一个子代理，让它再派一个子代理去读 README.md 的第一行，然后把结果告诉我。',
    assert(ctx) {
      const checks = [];
      check(checks, '主会话 launch 总数=1', ctx.launches.length === 1, `launch=${ctx.launches.length}`);
      const ce = childEvents(ctx);
      const nested = ce.filter(e => e.name === 'subagent');
      check(checks, '子代理无 subagent 工具调用', nested.length === 0, `childEvents=${ce.length}, subagent=${nested.length}`);
      return final(checks, { launchCount: ctx.launches.length, childEvents: ce.length });
    }
  },
  {
    id: 'A08', title: '结果截断', timeoutMs: 300000,
    config: { subagent_result_max_chars: 200 },
    prompt: '派一个子代理把 README.md 的全文原样输出给我。',
    assert(ctx) {
      const checks = [];
      check(checks, '父级派发子代理', ctx.launches.length >= 1, `launch=${ctx.launches.length}`);
      const notices = noticeMessages(ctx.lines);
      const noticeText = notices.map(m => m.content || '').join('\n');
      if (!notices.length || noticeText.length === 0) return skip('无通知（子任务未完成或触发失败）', checks);
      check(checks, '通知包含「已截断」', noticeText.includes('已截断'), noticeText.slice(0, 160));
      check(checks, '通知长度受限 <600 字符', noticeText.length < 600, `len=${noticeText.length}`);
      const childLen = childText(ctx).length;
      if (childLen < 200) return skip(`子代理输出 ${childLen} <200 字符`, checks);
      return final(checks, { launchCount: ctx.launches.length, noticeLen: noticeText.length, childLen });
    }
  }
];

module.exports = { cases, messages, assistantText, noticeMessages, toolMessages, eventLogs };

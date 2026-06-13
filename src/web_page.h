#pragma once
#include <string>

// MeepleMind Web UI — embedded as C++ raw string literal.
// Served by Crow from memory; no static file serving needed.

static const std::string MEEPLE_WEB_PAGE = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>MeepleMind</title>
<script src="https://cdn.jsdelivr.net/npm/chart.js@4.4.7/dist/chart.umd.min.js"></script>
<style>
*, *::before, *::after { box-sizing: border-box; margin: 0; padding: 0; }

:root {
  --bg:      #1a1a1a;
  --panel:   #222222;
  --border:  #333333;
  --input:   #2a2a2a;
  --text:    #e0e0e0;
  --muted:   #888888;
  --user:    #4a9eff;
  --error:   #ff6b6b;
  --orch:    #e0e0e0;
  --mech:    #4ec9e0;
  --coder:   #6adc6a;
  --sim:     #f0c060;
  --balance: #c678dd;
  --play:    #7ab4ff;
  --game:    #88c0d0;
  --accent:  #4a9eff;
}

html, body {
  height: 100%;
  background: var(--bg);
  color: var(--text);
  font-family: 'Menlo', 'Consolas', 'Monaco', monospace;
  font-size: 13px;
  overflow: hidden;
}

/* ── Layout ── */
#app {
  display: flex;
  flex-direction: column;
  height: 100vh;
}

#topbar {
  display: flex;
  align-items: center;
  padding: 6px 14px;
  background: #111;
  border-bottom: 1px solid var(--border);
  gap: 12px;
  flex-shrink: 0;
}

#topbar .logo {
  font-weight: bold;
  color: var(--accent);
  font-size: 14px;
  letter-spacing: 1px;
}

#topbar .model-info {
  color: var(--muted);
  font-size: 11px;
  margin-left: auto;
}

#status-dot {
  width: 8px; height: 8px;
  border-radius: 50%;
  background: #555;
  transition: background 0.3s;
}
#status-dot.thinking { background: #f0c060; animation: pulse 1s infinite; }
#status-dot.ready    { background: #6adc6a; }

@keyframes pulse { 0%,100%{opacity:1} 50%{opacity:0.4} }

#status-text {
  font-size: 11px;
  color: var(--muted);
}

#panels {
  display: flex;
  flex: 1;
  min-height: 0;
  overflow: hidden;
}

/* ── Chat panel ── */
#chat-panel {
  display: flex;
  flex-direction: column;
  flex: 1;
  min-width: 0;
  border-right: 1px solid var(--border);
}

#chat-panel.full-width { flex: 1; }

#chat-header {
  padding: 6px 14px;
  background: #1e1e1e;
  border-bottom: 1px solid var(--border);
  font-size: 11px;
  color: var(--muted);
  letter-spacing: 0.5px;
  flex-shrink: 0;
}

#chat-log {
  flex: 1;
  overflow-y: auto;
  padding: 10px 14px;
  display: flex;
  flex-direction: column;
  gap: 2px;
  scroll-behavior: smooth;
}

#chat-log::-webkit-scrollbar { width: 6px; }
#chat-log::-webkit-scrollbar-track { background: var(--bg); }
#chat-log::-webkit-scrollbar-thumb { background: var(--border); border-radius: 3px; }

.msg {
  padding: 2px 0;
  white-space: pre-wrap;
  word-break: break-word;
  line-height: 1.55;
}

.msg.user-msg {
  color: var(--user);
}
.msg.user-msg::before { content: '❯ '; opacity: 0.7; }

.msg.error-msg { color: var(--error); }

.msg.system-msg { color: var(--muted); font-style: italic; }

.msg-block { margin: 6px 0; }

.agent-label {
  font-weight: bold;
  font-size: 11px;
  padding: 1px 6px;
  border-radius: 3px;
  display: inline-block;
  margin-bottom: 3px;
}

.label-ORCHESTRATOR { color: var(--orch); background: #2a2a2a; border: 1px solid #444; }
.label-MECHANIC     { color: var(--mech); background: #1a2e33; border: 1px solid #2a5060; }
.label-CODER        { color: var(--coder); background: #1a2e1a; border: 1px solid #2a5030; }
.label-SIM          { color: var(--sim); background: #2e2a14; border: 1px solid #504a20; }
.label-BALANCE      { color: var(--balance); background: #261a2e; border: 1px solid #442a50; }
.label-PLAYTESTER   { color: var(--play); background: #1a1e2e; border: 1px solid #2a3050; }

.msg-body {
  color: var(--text);
  padding-left: 2px;
}
.msg-body strong { color: var(--accent); }
.msg-body em { color: #aaa; font-style: italic; }
.msg-body code { background: #1e1e1e; border: 1px solid #333; border-radius: 3px; padding: 1px 4px; font-size: 0.9em; }
.msg-body pre { background: #111; border: 1px solid #333; border-radius: 4px; padding: 8px; margin: 4px 0; overflow-x: auto; }
.msg-body pre code { background: none; border: none; padding: 0; }
.msg-body ul { margin: 4px 0 4px 16px; padding: 0; }
.msg-body li { margin: 2px 0; }
.msg-body hr { border: none; border-top: 1px solid #333; margin: 6px 0; }

.thinking-indicator {
  color: var(--muted);
  font-style: italic;
  padding: 4px 0;
  display: none;
}
.thinking-indicator.visible { display: block; }
.thinking-indicator::after { content: '...'; animation: dots 1.2s infinite; }
@keyframes dots { 0%{content:'.'} 40%{content:'..'} 80%{content:'...'} }

#chat-input-area {
  display: flex;
  align-items: flex-end;
  padding: 8px 10px;
  border-top: 1px solid var(--border);
  background: #1e1e1e;
  gap: 8px;
  flex-shrink: 0;
}

#chat-input {
  flex: 1;
  background: var(--input);
  border: 1px solid var(--border);
  border-radius: 4px;
  color: var(--text);
  font-family: inherit;
  font-size: 13px;
  padding: 7px 10px;
  resize: none;
  min-height: 36px;
  max-height: 120px;
  outline: none;
  overflow-y: auto;
}
#chat-input:focus { border-color: var(--accent); }
#chat-input::placeholder { color: var(--muted); }

#chat-send {
  background: var(--accent);
  border: none;
  border-radius: 4px;
  color: #fff;
  font-family: inherit;
  font-size: 12px;
  font-weight: bold;
  padding: 7px 14px;
  cursor: pointer;
  white-space: nowrap;
  height: 36px;
}
#chat-send:hover { background: #6ab0ff; }
#chat-send:disabled { background: #333; color: #666; cursor: not-allowed; }

/* ── Game panel ── */
#game-panel {
  display: none;
  flex-direction: column;
  width: 45%;
  min-width: 300px;
  max-width: 700px;
  flex-shrink: 0;
}
#game-panel.visible { display: flex; }

#game-header {
  display: flex;
  align-items: center;
  padding: 6px 14px;
  background: #1e2832;
  border-bottom: 1px solid #2a3a48;
  gap: 8px;
  flex-shrink: 0;
}

#game-title {
  font-size: 11px;
  color: var(--game);
  letter-spacing: 0.5px;
  font-weight: bold;
  flex: 1;
}

.panel-btn {
  background: none;
  border: 1px solid #2a3a48;
  color: #4a6a7a;
  font-size: 11px;
  cursor: pointer;
  padding: 2px 7px;
  border-radius: 3px;
  line-height: 1.4;
}
.panel-btn:hover { background: #2a3a48; color: #ccd6e0; }
#panel-refresh { display: none; }
#game-panel.doc-mode #panel-refresh { display: inline-block; }

#game-board {
  flex: 1;
  overflow-y: auto;
  padding: 10px 14px;
  background: #1a2028;
  font-family: 'Menlo', 'Consolas', 'Monaco', monospace;
  font-size: 12px;
  white-space: pre;
  color: #ccd6e0;
  line-height: 1.5;
}
#game-board.html-mode {
  white-space: normal;
  font-size: 13px;
}
#game-board::-webkit-scrollbar { width: 5px; }
#game-board::-webkit-scrollbar-thumb { background: #2a3a48; border-radius: 3px; }

#game-log {
  max-height: 120px;
  overflow-y: auto;
  padding: 6px 14px;
  border-top: 1px solid #2a3a48;
  background: #161e26;
  font-size: 12px;
  color: var(--muted);
  white-space: pre-wrap;
  display: none;
}
#game-log.has-content { display: block; }
#game-log::-webkit-scrollbar { width: 5px; }
#game-log::-webkit-scrollbar-thumb { background: #2a3a48; border-radius: 3px; }

#game-input-area {
  display: flex;
  align-items: center;
  padding: 8px 10px;
  border-top: 1px solid #2a3a48;
  background: #1a2028;
  gap: 8px;
  flex-shrink: 0;
}

#game-input-area label {
  color: var(--game);
  font-size: 11px;
  white-space: nowrap;
  font-weight: bold;
}

#game-input {
  flex: 1;
  background: #0f161e;
  border: 1px solid #2a3a48;
  border-radius: 4px;
  color: #ccd6e0;
  font-family: inherit;
  font-size: 13px;
  padding: 6px 10px;
  outline: none;
}
#game-input:focus { border-color: var(--game); }
#game-input::placeholder { color: #445566; }
#game-panel.doc-mode #game-input-area { display: none; }

#game-send {
  background: #2a4a5a;
  border: none;
  border-radius: 4px;
  color: var(--game);
  font-family: inherit;
  font-size: 12px;
  font-weight: bold;
  padding: 6px 12px;
  cursor: pointer;
  height: 32px;
}
#game-send:hover { background: #3a5a6a; }

/* ── Approval modal ── */
#approval-modal {
  display: none;
  position: fixed;
  inset: 0;
  background: rgba(0,0,0,0.7);
  z-index: 100;
  align-items: center;
  justify-content: center;
}
#approval-modal.visible { display: flex; }

#approval-box {
  background: #252525;
  border: 1px solid #ff6b6b;
  border-radius: 6px;
  padding: 20px 24px;
  max-width: 500px;
  width: 90%;
}
#approval-box h3 {
  color: #ff6b6b;
  margin-bottom: 10px;
  font-size: 13px;
}
#approval-desc {
  color: var(--text);
  background: #1a1a1a;
  border: 1px solid #333;
  border-radius: 4px;
  padding: 8px 10px;
  font-size: 12px;
  white-space: pre-wrap;
  margin-bottom: 14px;
  max-height: 200px;
  overflow-y: auto;
}
.approval-btns {
  display: flex;
  gap: 10px;
  justify-content: flex-end;
}
.btn-approve {
  background: #2a5a2a;
  border: 1px solid #4a9a4a;
  color: #6adc6a;
  border-radius: 4px;
  padding: 7px 18px;
  cursor: pointer;
  font-family: inherit;
  font-size: 12px;
  font-weight: bold;
}
.btn-approve:hover { background: #3a7a3a; }
.btn-deny {
  background: #3a1a1a;
  border: 1px solid #7a3a3a;
  color: #ff6b6b;
  border-radius: 4px;
  padding: 7px 18px;
  cursor: pointer;
  font-family: inherit;
  font-size: 12px;
  font-weight: bold;
}
.btn-deny:hover { background: #5a2a2a; }

/* ── Input request modal ── */
#input-modal {
  display: none;
  position: fixed;
  inset: 0;
  background: rgba(0,0,0,0.7);
  z-index: 100;
  align-items: center;
  justify-content: center;
}
#input-modal.visible { display: flex; }
#input-box {
  background: #252525;
  border: 1px solid #4a9eff;
  border-radius: 6px;
  padding: 20px 24px;
  max-width: 500px;
  width: 90%;
}
#input-question {
  color: var(--text);
  margin-bottom: 12px;
  font-size: 13px;
}
#input-answer {
  width: 100%;
  background: var(--input);
  border: 1px solid var(--border);
  border-radius: 4px;
  color: var(--text);
  font-family: inherit;
  font-size: 13px;
  padding: 7px 10px;
  margin-bottom: 12px;
  outline: none;
}
#input-answer:focus { border-color: var(--accent); }
#input-submit {
  background: var(--accent);
  border: none;
  border-radius: 4px;
  color: #fff;
  font-family: inherit;
  font-size: 12px;
  font-weight: bold;
  padding: 7px 18px;
  cursor: pointer;
  float: right;
}
#shutdown-overlay {
  display: none;
  position: fixed;
  inset: 0;
  background: rgba(0,0,0,0.88);
  z-index: 200;
  align-items: center;
  justify-content: center;
}
#shutdown-overlay.visible { display: flex; }
#shutdown-box {
  text-align: center;
  color: #ccd6e0;
  padding: 40px;
}
#shutdown-box h2 { margin: 0 0 12px; font-size: 1.4em; color: #e87070; }
#shutdown-box p  { color: #7a8a9a; font-size: 13px; }

/* ── Analysis panel ── */
#analysis-panel {
  display: none;
  flex-direction: column;
  width: 38%;
  min-width: 320px;
  max-width: 620px;
  flex-shrink: 0;
  border-left: 1px solid var(--border);
}
#analysis-panel.visible { display: flex; }

#analysis-header {
  display: flex;
  align-items: center;
  padding: 6px 14px;
  background: #261a2e;
  border-bottom: 1px solid #442a50;
  gap: 8px;
  flex-shrink: 0;
}
#analysis-title {
  font-size: 11px;
  color: var(--balance);
  letter-spacing: 0.5px;
  font-weight: bold;
  flex: 1;
}
#analysis-header .panel-btn { border-color: #442a50; color: #8a6a9a; }
#analysis-header .panel-btn:hover { background: #442a50; color: #e0d0ea; }

#analysis-body {
  flex: 1;
  overflow-y: auto;
  padding: 12px 14px;
  background: #1e1824;
}
#analysis-body::-webkit-scrollbar { width: 5px; }
#analysis-body::-webkit-scrollbar-thumb { background: #442a50; border-radius: 3px; }

#analysis-meta {
  color: var(--muted);
  font-size: 11px;
  margin-bottom: 10px;
}

.chart-box {
  background: #181220;
  border: 1px solid #332440;
  border-radius: 5px;
  padding: 10px;
  margin-bottom: 12px;
}
.chart-box h4 {
  color: var(--balance);
  font-size: 11px;
  font-weight: bold;
  margin-bottom: 8px;
  letter-spacing: 0.5px;
}
.chart-box canvas { max-height: 180px; }

.analysis-list {
  background: #181220;
  border: 1px solid #332440;
  border-radius: 5px;
  padding: 10px;
  margin-bottom: 12px;
  font-size: 12px;
}
.analysis-list h4 {
  color: var(--balance);
  font-size: 11px;
  font-weight: bold;
  margin-bottom: 6px;
  letter-spacing: 0.5px;
}
.analysis-list li { margin: 3px 0 3px 16px; color: #d0c4dc; }
.analysis-list .empty { color: var(--muted); font-style: italic; }
.analysis-fallback { color: #d0c4dc; font-size: 12px; white-space: pre-wrap; }

/* ── Game subpanels (get_display_panels) ── */
.subpanel {
  border: 1px solid #2a3a48;
  border-radius: 5px;
  margin-bottom: 8px;
  background: #161e26;
  overflow: hidden;
}
.subpanel summary {
  cursor: pointer;
  padding: 6px 10px;
  background: #1e2832;
  color: var(--game);
  font-size: 11px;
  font-weight: bold;
  letter-spacing: 0.5px;
  user-select: none;
  list-style: none;
}
.subpanel summary::-webkit-details-marker { display: none; }
.subpanel summary::before { content: '\25B8 '; color: #4a6a7a; }
.subpanel[open] summary::before { content: '\25BE '; }
.subpanel pre {
  padding: 8px 10px;
  margin: 0;
  white-space: pre;
  overflow-x: auto;
  font-family: inherit;
  font-size: 12px;
  color: #ccd6e0;
  line-height: 1.5;
}

/* ── Active agent chip (chat header) ── */
#chat-header {
  display: flex;
  align-items: center;
  gap: 8px;
}
#chat-header .chat-header-text { flex: 1; }
#active-agent {
  font-size: 10px;
  font-weight: bold;
  padding: 1px 6px;
  border-radius: 3px;
  display: none;
}
#active-agent.visible { display: inline-block; }
#active-agent.pulsing { animation: pulse 1s infinite; }
</style>
</head>
<body>
<div id="app">

  <!-- Top bar -->
  <div id="topbar">
    <span class="logo">MEEPLE<span style="color:#666">MIND</span></span>
    <div id="status-dot"></div>
    <span id="status-text">ready</span>
    <span class="model-info" id="model-info"></span>
  </div>

  <!-- Main panels -->
  <div id="panels">

    <!-- Chat -->
    <div id="chat-panel">
      <div id="chat-header"><span class="chat-header-text">CHAT &mdash; <span id="project-title">Board Game Design Assistant</span></span><span id="active-agent"></span></div>
      <div id="chat-log">
        <div class="thinking-indicator" id="thinking">thinking</div>
      </div>
      <div id="chat-input-area">
        <textarea id="chat-input" rows="1"
          placeholder="Ask anything… or /help for commands"></textarea>
        <button id="chat-send">Send</button>
      </div>
    </div>

    <!-- Game -->
    <div id="game-panel">
      <div id="game-header">
        <span style="color:#4a6a7a;font-size:10px">&#9654;</span>
        <span id="game-title">GAME</span>
        <button class="panel-btn" id="panel-refresh" title="Reload file" onclick="refreshDoc()">&#8635;</button>
        <button class="panel-btn" id="panel-close"   title="Close panel"  onclick="closePanel()">&#10005;</button>
      </div>
      <div id="game-board"></div>
      <div id="game-log"></div>
      <div id="game-input-area">
        <label>MOVE &rsaquo;</label>
        <input id="game-input" type="text" placeholder="Enter your move…" autocomplete="off">
        <button id="game-send">Play</button>
      </div>
    </div>

    <!-- Analysis -->
    <div id="analysis-panel">
      <div id="analysis-header">
        <span style="color:#8a6a9a;font-size:10px">&#9632;</span>
        <span id="analysis-title">ANALYSIS</span>
        <button class="panel-btn" title="Close panel" onclick="closeAnalysis()">&#10005;</button>
      </div>
      <div id="analysis-body">
        <div id="analysis-meta"></div>
        <div class="chart-box"><h4>WIN RATES</h4><canvas id="chart-wins"></canvas></div>
        <div class="chart-box"><h4>TURNS &amp; RETRIES</h4><canvas id="chart-turns"></canvas></div>
        <div class="analysis-list" id="analysis-dominant"><h4>DOMINANT STRATEGIES</h4><ul></ul></div>
        <div class="analysis-list" id="analysis-intents"><h4>INTENT RATES</h4><ul></ul></div>
      </div>
    </div>
  </div>

</div>

<!-- Approval modal -->
<div id="approval-modal">
  <div id="approval-box">
    <h3>&#9888; Approval Required</h3>
    <div id="approval-desc"></div>
    <div class="approval-btns">
      <button class="btn-deny"    onclick="sendApproval(false)">Deny</button>
      <button class="btn-approve" onclick="sendApproval(true)">Approve</button>
    </div>
  </div>
</div>

<!-- Input request modal -->
<div id="input-modal">
  <div id="input-box">
    <div id="input-question"></div>
    <input id="input-answer" type="text" placeholder="Your answer…">
    <button id="input-submit" onclick="submitInput()">OK</button>
  </div>
</div>

<!-- Shutdown overlay -->
<div id="shutdown-overlay">
  <div id="shutdown-box">
    <div style="font-size:2em;margin-bottom:12px">&#9209;</div>
    <h2>MeepleMind stopped</h2>
    <p>The server process has exited. Close this tab or restart meeple to continue.</p>
  </div>
</div>

<script>
// ── State ──────────────────────────────────────────────────────────────────
let lastSeq      = 0;
let processing   = false;
let gameVisible  = false;
let analysisVisible = false;
let pollErrors   = 0;
const charts = { wins: null, turns: null }; // Chart.js instances
const collapsedPanels = {};                 // subpanel title -> collapsed bool
const MAX_POLL_ERRORS = 3;
const AGENT_COLORS = {
  'ORCHESTRATOR': 'label-ORCHESTRATOR',
  'MECHANIC':     'label-MECHANIC',
  'CODER':        'label-CODER',
  'SIM':          'label-SIM',
  'BALANCE':      'label-BALANCE',
  'PLAYTESTER':   'label-PLAYTESTER',
};

// ── DOM refs ────────────────────────────────────────────────────────────────
const chatLog    = document.getElementById('chat-log');
const chatInput  = document.getElementById('chat-input');
const chatSend   = document.getElementById('chat-send');
const gamePanel  = document.getElementById('game-panel');
const gameBoard  = document.getElementById('game-board');

// ── Board renderer (generated once by LLM, applied client-side) ─────────────
let boardRenderer    = null; // (raw: string) => htmlString
let lastBoardContent = null; // track last rendered content to avoid flicker
let lastRendererJs   = null; // skip recompile/cache-reset when renderer unchanged

function applyBoardRenderer(js) {
  if (js === lastRendererJs) return; // unchanged — keep render cache intact
  lastRendererJs = js;
  if (!js) { boardRenderer = null; lastBoardContent = null; return; }
  try {
    // eslint-disable-next-line no-eval
    boardRenderer = eval('(' + js + ')');
    lastBoardContent = null; // force re-render with new renderer
  } catch(e) {
    console.warn('Board renderer compile error:', e);
    boardRenderer = null;
    appendSystemMsg('⚠ Board renderer compile error: ' + e.message + '. Showing raw output.');
  }
}

function appendSystemMsg(text) {
  const div = document.createElement('div');
  div.className = 'msg system-msg';
  div.textContent = text;
  const thinkEl = document.getElementById('thinking');
  chatLog.insertBefore(div, thinkEl);
  chatLog.scrollTop = chatLog.scrollHeight;
}

// Structured subpanels from Lua get_display_panels() — collapsible sections.
// Open/closed choices persist across re-renders via collapsedPanels.
function renderPanels(panels) {
  gameBoard.classList.add('html-mode');
  gameBoard.innerHTML = '';
  for (const p of panels) {
    const title = p.title || 'Panel';
    const det = document.createElement('details');
    det.className = 'subpanel';
    det.open = !collapsedPanels[title];
    const sum = document.createElement('summary');
    sum.textContent = title;
    det.appendChild(sum);
    const pre = document.createElement('pre');
    pre.textContent = p.content || '';
    det.appendChild(pre);
    det.addEventListener('toggle', () => { collapsedPanels[title] = !det.open; });
    gameBoard.appendChild(det);
  }
}

function renderBoard(raw, isHtml, panels) {
  // Only update DOM when content actually changed — prevents selection flicker on every poll
  const hasPanels = Array.isArray(panels) && panels.length > 0;
  const cacheKey = (boardRenderer ? 'r:' : hasPanels ? 'p:' + JSON.stringify(panels) : isHtml ? 'h:' : 't:') + raw;
  if (cacheKey === lastBoardContent) return;
  lastBoardContent = cacheKey;

  // Priority: LLM board renderer > structured subpanels > html > raw text
  if (boardRenderer) {
    try {
      gameBoard.classList.add('html-mode');
      gameBoard.innerHTML = boardRenderer(raw);
      return;
    } catch(e) { /* fallback below */ }
  }
  if (hasPanels) {
    renderPanels(panels);
    return;
  }
  if (isHtml) {
    gameBoard.classList.add('html-mode');
    gameBoard.innerHTML = raw;
  } else {
    gameBoard.classList.remove('html-mode');
    gameBoard.textContent = raw;
  }
}
const gameLogEl  = document.getElementById('game-log');
const gameTitle  = document.getElementById('game-title');
const gameInput  = document.getElementById('game-input');
const gameSend   = document.getElementById('game-send');
const thinking   = document.getElementById('thinking');
const statusDot  = document.getElementById('status-dot');
const statusText = document.getElementById('status-text');
const approvalModal = document.getElementById('approval-modal');
const approvalDesc  = document.getElementById('approval-desc');
const inputModal = document.getElementById('input-modal');
const inputQuestion = document.getElementById('input-question');
const inputAnswer   = document.getElementById('input-answer');

// ── Markdown renderer ──────────────────────────────────────────────────────
function renderMarkdown(text) {
  // Escape HTML first
  let s = text
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;');
  // Code blocks (``` ... ```) — preserve newlines inside
  s = s.replace(/```(\w*)\n?([\s\S]*?)```/g, (_, lang, code) =>
    '<pre><code>' + code.trimEnd() + '</code></pre>');
  // Inline code
  s = s.replace(/`([^`]+)`/g, '<code>$1</code>');
  // Bold+italic ***text***
  s = s.replace(/\*\*\*([^*]+)\*\*\*/g, '<strong><em>$1</em></strong>');
  // Bold **text**
  s = s.replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>');
  // Italic *text*
  s = s.replace(/\*([^*\n]+)\*/g, '<em>$1</em>');
  // Headers ### ## #
  s = s.replace(/^#{3} (.+)$/gm, '<strong>$1</strong>');
  s = s.replace(/^#{2} (.+)$/gm, '<strong>$1</strong>');
  s = s.replace(/^# (.+)$/gm, '<strong>$1</strong>');
  // Unordered lists: lines starting with "- " or "* "
  s = s.replace(/^[-*] (.+)$/gm, '<li>$1</li>');
  s = s.replace(/(<li>.*<\/li>\n?)+/g, m => '<ul>' + m + '</ul>');
  // Horizontal rule
  s = s.replace(/^---+$/gm, '<hr>');
  // Preserve newlines outside block elements
  s = s.replace(/\n/g, '<br>');
  // Clean up <br> inside <ul>/<li>/<pre>
  s = s.replace(/<\/li><br>/g, '</li>');
  s = s.replace(/<ul><br>/g, '<ul>');
  s = s.replace(/<br><\/ul>/g, '</ul>');
  s = s.replace(/<pre><code><br>/g, '<pre><code>');
  return s;
}

// ── Render message ─────────────────────────────────────────────────────────
function appendMessage(msg) {
  // Remove thinking indicator temporarily, re-add after
  const thinkEl = document.getElementById('thinking');

  if (msg.type === 'chat') {
    const agent = msg.agent || '';
    const isUser = (agent === 'user');
    const isSystem = (agent === 'system');

    if (isUser) {
      const div = document.createElement('div');
      div.className = 'msg user-msg';
      div.textContent = msg.text;
      chatLog.insertBefore(div, thinkEl);
    } else if (agent && AGENT_COLORS[agent]) {
      setActiveAgent(agent);
      // Agent block
      const block = document.createElement('div');
      block.className = 'msg-block';

      const label = document.createElement('div');
      label.className = 'agent-label ' + AGENT_COLORS[agent];
      label.textContent = '[' + agent + ']';
      block.appendChild(label);

      const body = document.createElement('div');
      body.className = 'msg-body';
      body.innerHTML = renderMarkdown(msg.text);
      block.appendChild(body);

      chatLog.insertBefore(block, thinkEl);
    } else {
      // System notices like "[CODER] thinking..." carry the active agent label
      const m = /^\[([A-Z]+)\]/.exec(msg.text || '');
      if (m && AGENT_COLORS[m[1]]) setActiveAgent(m[1]);
      const div = document.createElement('div');
      div.className = 'msg' + (msg.is_error ? ' error-msg' : ' system-msg');
      div.innerHTML = renderMarkdown(msg.text);
      chatLog.insertBefore(div, thinkEl);
    }
  } else if (msg.type === 'game_log') {
    gameLogEl.textContent += msg.text;
    gameLogEl.classList.add('has-content');
    gameLogEl.scrollTop = gameLogEl.scrollHeight;
  } else if (msg.type === 'game_title') {
    gameTitle.textContent = msg.text || 'GAME';
  } else if (msg.type === 'project_title') {
    const t = msg.text || '';
    document.getElementById('project-title').textContent = t || 'Board Game Design Assistant';
    document.title = t ? 'MeepleMind — ' + t : 'MeepleMind';
  } else if (msg.type === 'board_renderer') {
    applyBoardRenderer(msg.text);
    if (boardRenderer) refreshBoard(); // re-render current board immediately
  } else if (msg.type === 'analysis') {
    fetchAnalysis(); // new /analyze data available — pull and render
  } else if (msg.type === 'approval') {
    approvalDesc.textContent = msg.text;
    approvalModal.classList.add('visible');
  } else if (msg.type === 'input_request') {
    inputQuestion.textContent = msg.text;
    inputAnswer.value = '';
    inputModal.classList.add('visible');
    setTimeout(() => inputAnswer.focus(), 50);
  }

  // Auto-scroll chat
  if (msg.type === 'chat') {
    chatLog.scrollTop = chatLog.scrollHeight;
  }
}

// ── Poll loop ──────────────────────────────────────────────────────────────
async function poll() {
  try {
    const r = await fetch('/api/poll?since=' + lastSeq);
    if (!r.ok) { handlePollError(); return; }
    pollErrors = 0;
    const data = await r.json();

    for (const msg of (data.messages || [])) {
      if (msg.seq > lastSeq) {
        lastSeq = msg.seq;
        appendMessage(msg);
      }
    }

    // Update processing state
    processing = data.processing;
    const agentChip = document.getElementById('active-agent');
    if (processing) {
      statusDot.className = 'thinking';
      statusText.textContent = 'thinking…';
      thinking.classList.add('visible');
      chatSend.disabled = true;
      agentChip.classList.add('pulsing');
    } else {
      statusDot.className = 'ready';
      statusText.textContent = 'ready';
      thinking.classList.remove('visible');
      chatSend.disabled = false;
      agentChip.classList.remove('pulsing');
    }

    // Approval modal: hide if resolved server-side
    if (!data.approval_pending) {
      approvalModal.classList.remove('visible');
    }

    // Game panel
    if (data.game_visible !== gameVisible) {
      gameVisible = data.game_visible;
      if (gameVisible) {
        gamePanel.classList.add('visible');
      } else {
        gamePanel.classList.remove('visible');
      }
    }
    if (data.doc_mode) {
      gamePanel.classList.add('doc-mode');
    } else {
      gamePanel.classList.remove('doc-mode');
    }

    // Analysis panel — appears when /analyze data arrives (same pattern as game panel)
    if (data.analysis_visible !== analysisVisible) {
      analysisVisible = data.analysis_visible;
      const ap = document.getElementById('analysis-panel');
      if (analysisVisible) {
        ap.classList.add('visible');
        fetchAnalysis(); // covers late-joining browsers
      } else {
        ap.classList.remove('visible');
      }
    }

    // Fetch game board if game visible
    if (gameVisible) await refreshBoard();

  } catch(e) { handlePollError(); }
}

function handlePollError() {
  pollErrors++;
  if (pollErrors >= MAX_POLL_ERRORS) {
    clearInterval(pollInterval);
    document.getElementById('shutdown-overlay').classList.add('visible');
  }
}

// ── Refresh game board ─────────────────────────────────────────────────────
async function refreshBoard() {
  try {
    const r = await fetch('/api/game_state');
    if (!r.ok) return;
    const d = await r.json();
    if (d.renderer !== undefined) applyBoardRenderer(d.renderer);
    if (d.board !== undefined) renderBoard(d.board, d.board_html, d.panels);
    if (d.title) gameTitle.textContent = d.title;
  } catch(e) {}
}

// ── Active agent chip ──────────────────────────────────────────────────────
function setActiveAgent(agent) {
  const chip = document.getElementById('active-agent');
  if (!agent || !AGENT_COLORS[agent]) return;
  chip.textContent = agent;
  chip.className = AGENT_COLORS[agent] + ' visible' + (processing ? ' pulsing' : '');
}

// ── Analysis dashboard ─────────────────────────────────────────────────────
async function fetchAnalysis() {
  try {
    const r = await fetch('/api/analysis');
    if (!r.ok) return;
    const d = await r.json();
    if (d && d.available) renderAnalysis(d);
  } catch(e) {}
}

function fillList(boxId, items) {
  const ul = document.querySelector('#' + boxId + ' ul');
  ul.innerHTML = '';
  if (!items.length) {
    const li = document.createElement('li');
    li.className = 'empty';
    li.textContent = '(none detected)';
    ul.appendChild(li);
    return;
  }
  for (const it of items) {
    const li = document.createElement('li');
    li.textContent = it;
    ul.appendChild(li);
  }
}

function renderAnalysis(d) {
  const players = d.players || [];
  const ids     = players.map(p => p.id);

  // Meta line
  document.getElementById('analysis-meta').textContent =
    d.game + ' — ' + d.total_games + ' games'
    + (d.files > 1 ? ' across ' + d.files + ' sessions' : '')
    + ' | avg ' + (d.avg_turns || 0).toFixed(1) + ' turns/game';

  // Charts (Chart.js from CDN — text fallback when offline)
  if (typeof Chart === 'undefined') {
    for (const id of ['chart-wins', 'chart-turns']) {
      const cv = document.getElementById(id);
      const fb = document.createElement('div');
      fb.className = 'analysis-fallback';
      fb.textContent = players.map(p =>
        p.id + ': ' + p.win_pct.toFixed(1) + '% wins, '
        + p.retry_pct.toFixed(1) + '% retries').join('\n');
      cv.replaceWith(fb);
    }
  } else {
    const gridColor = '#332440', tickColor = '#8a7a9a';
    const axisOpts = (max) => ({
      x: { ticks: { color: tickColor }, grid: { color: gridColor } },
      y: { beginAtZero: true, max, ticks: { color: tickColor }, grid: { color: gridColor } }
    });
    if (charts.wins) charts.wins.destroy();
    charts.wins = new Chart(document.getElementById('chart-wins'), {
      type: 'bar',
      data: {
        labels: ids,
        datasets: [{
          label: 'win %',
          data: players.map(p => p.win_pct),
          backgroundColor: players.map(p => p.dominant ? '#e06c75' : '#c678dd'),
        }]
      },
      options: {
        plugins: { legend: { display: false } },
        scales: axisOpts(100),
      }
    });
    if (charts.turns) charts.turns.destroy();
    charts.turns = new Chart(document.getElementById('chart-turns'), {
      type: 'bar',
      data: {
        labels: ids,
        datasets: [
          { label: 'avg turns/game', data: players.map(p => p.avg_turns_per_game),
            backgroundColor: '#7ab4ff' },
          { label: 'retry %', data: players.map(p => p.retry_pct),
            backgroundColor: '#f0c060' },
        ]
      },
      options: {
        plugins: { legend: { labels: { color: tickColor, boxWidth: 10, font: { size: 10 } } } },
        scales: axisOpts(undefined),
      }
    });
  }

  // Dominant strategies
  fillList('analysis-dominant', d.dominant || []);

  // Intent rates: "blocking — p1 40% | p2 10%"
  fillList('analysis-intents', (d.intents || []).map(it =>
    it.name + ' — ' + Object.entries(it.rates || {})
      .map(([pid, r]) => pid + ' ' + Number(r).toFixed(0) + '%').join(' | ')));
}

function closeAnalysis() {
  document.getElementById('analysis-panel').classList.remove('visible');
  analysisVisible = false;
  fetch('/api/close_analysis', { method: 'POST' }).catch(() => {});
}

// ── Send chat ──────────────────────────────────────────────────────────────
async function sendChat() {
  const text = chatInput.value.trim();
  if (!text) return;
  chatHistory.unshift(text);
  if (chatHistory.length > 200) chatHistory.pop();
  histIdx = -1;
  histDraft = '';
  chatInput.value = '';
  resizeTextarea();

  try {
    await fetch('/api/chat', {
      method: 'POST',
      headers: {'Content-Type':'application/json'},
      body: JSON.stringify({input: text})
    });
  } catch(e) {}
}

// ── Send game move ─────────────────────────────────────────────────────────
async function sendGameMove() {
  const text = gameInput.value.trim();
  if (!text) return;
  gameInput.value = '';
  try {
    await fetch('/api/game_input', {
      method: 'POST',
      headers: {'Content-Type':'application/json'},
      body: JSON.stringify({input: text})
    });
  } catch(e) {}
}

// ── Approval ───────────────────────────────────────────────────────────────
async function sendApproval(approved) {
  approvalModal.classList.remove('visible');
  try {
    await fetch('/api/approve', {
      method: 'POST',
      headers: {'Content-Type':'application/json'},
      body: JSON.stringify({approved})
    });
  } catch(e) {}
}

// ── Input submit ───────────────────────────────────────────────────────────
async function submitInput() {
  const text = inputAnswer.value;
  inputModal.classList.remove('visible');
  try {
    await fetch('/api/input', {
      method: 'POST',
      headers: {'Content-Type':'application/json'},
      body: JSON.stringify({text})
    });
  } catch(e) {}
}

// ── Auto-resize textarea ───────────────────────────────────────────────────
function resizeTextarea() {
  chatInput.style.height = 'auto';
  chatInput.style.height = Math.min(chatInput.scrollHeight, 120) + 'px';
}

// ── Chat input history (↑/↓) ──────────────────────────────────────────────
const chatHistory = [];
let histIdx = -1;
let histDraft = '';

// ── Event bindings ─────────────────────────────────────────────────────────
chatInput.addEventListener('input', resizeTextarea);
chatInput.addEventListener('keydown', e => {
  if (e.key === 'Enter' && !e.shiftKey) {
    e.preventDefault();
    sendChat();
    return;
  }
  if (e.key === 'ArrowUp') {
    e.preventDefault();
    if (chatHistory.length === 0) return;
    if (histIdx === -1) histDraft = chatInput.value;
    histIdx = Math.min(histIdx + 1, chatHistory.length - 1);
    chatInput.value = chatHistory[histIdx];
    resizeTextarea();
    setTimeout(() => chatInput.setSelectionRange(chatInput.value.length, chatInput.value.length), 0);
    return;
  }
  if (e.key === 'ArrowDown') {
    e.preventDefault();
    if (histIdx === -1) return;
    histIdx--;
    chatInput.value = histIdx === -1 ? histDraft : chatHistory[histIdx];
    resizeTextarea();
    setTimeout(() => chatInput.setSelectionRange(chatInput.value.length, chatInput.value.length), 0);
    return;
  }
});

// Esc: cancel in-flight LLM call
document.addEventListener('keydown', e => {
  if (e.key === 'Escape' && processing) {
    e.preventDefault();
    statusText.textContent = 'cancelling…';
    fetch('/api/cancel', { method: 'POST' }).catch(() => {});
  }
});

function closePanel() {
  gamePanel.classList.remove('visible');
  fetch('/api/close_panel', { method: 'POST' }).catch(() => {});
}

function refreshDoc() {
  fetch('/api/refresh_doc', { method: 'POST' }).catch(() => {});
}
chatSend.addEventListener('click', sendChat);

gameInput.addEventListener('keydown', e => {
  if (e.key === 'Enter') { e.preventDefault(); sendGameMove(); }
});
gameSend.addEventListener('click', sendGameMove);

inputAnswer.addEventListener('keydown', e => {
  if (e.key === 'Enter') { e.preventDefault(); submitInput(); }
});

// ── Init ───────────────────────────────────────────────────────────────────
statusDot.className = 'ready';
const pollInterval = setInterval(poll, 600);
poll();
</script>
</body>
</html>
)HTML";

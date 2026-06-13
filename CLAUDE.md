# MeepleMind — CLAUDE.md

Board game design & balance testing system. Multi-agent web app in C++17 + LuaJIT. Web UI via Crow HTTP server (localhost:8080).

## Build

```bash
./build.sh          # Release
./build.sh debug    # Debug
./build.sh clean    # Wipe build/ then rebuild
# Binary: build/meeple
```

## Run

```bash
# Basic run (Ollama local) — opens browser automatically
./build/meeple --provider ollama --model llama3.2

# With OpenRouter
./build/meeple --provider openrouter --or-key sk-or-... --or-model anthropic/claude-3.5-sonnet

# With Claude direct
./build/meeple --provider claude --claude-key sk-ant-... --claude-model claude-haiku-4-5-20251001

# Custom port
./build/meeple --provider ollama --model llama3.2 --port 9090

# Plain terminal mode (no web server, stdin/stdout)
./build/meeple --provider ollama --model llama3.2 --no-web
```

## Architecture

### Source files

| File | Role |
|------|------|
| `src/main.cpp` | REPL, agent dispatch, CLI parsing, AI profiles, debug logging, Crow routes |
| `src/llm_query.h` | Multi-provider LLM abstraction (Ollama/Gemini/OpenAI/Claude/OpenRouter) |
| `src/web_server.h` | WebState g_web — message queue, job queue, approval flow, board renderer |
| `src/web_page.h` | Embedded HTML/CSS/JS served at GET / (dark theme, dual-panel, board renderer) |
| `src/game_engine.h` | Lua simulation loop (bgai-style: load script → run N games → JSONL log) |
| `src/balance_stats.h` | JSONL → win rates, turn averages, dominant strategies |
| `src/knowledge.h` | BM25 search over boardgame_knowledge.jsonl |
| `src/game_session.h` | GameSession / SandboxSession / SimRunner structs |

### Vendor (header-only, in vendor/)

- `sol/sol.hpp` + `sol/config.hpp` — Lua ↔ C++ bindings (sol2)
- `nlohmann/json.hpp` — JSON parsing
- `ollama/ollama.hpp` — Ollama client
- `crow/crow_all.h` — Crow HTTP server (standalone Asio, no Boost)

### External deps (system)

- LuaJIT (required)
- libcurl (required)
- Asio standalone (required) — `brew install asio` / `apt install libasio-dev`

## Web UI

Crow HTTP server at `http://localhost:8080`. Browser opens automatically on startup.

```
┌─ CHAT ─────────────────────────────┐ ┌─ GAME ─────────────────────────────┐
│ [MECHANIC] Let's add a drafting    │ │  Round 3 — Player 1's turn         │
│ mechanic.                          │ │  (raw or LLM-rendered HTML board)  │
│ > @coder implement it              │ │                                     │
│ [CODER] Done — azul_logic.lua      │ │  > your move                       │
└────────────────────────────────────┘ └────────────────────────────────────┘
```

- **Chat panel** (left): assistant conversation — always visible. Header shows an **active-agent chip** (last agent that spoke; pulses while processing).
- **Game panel** (right): live board state — hidden at startup, auto-appears when game loads. If the script implements `get_display_panels()`, the board renders as **collapsible subpanels** (hand/board/scores); otherwise flattened raw text.
- **Analysis panel** (far right): balance dashboard — hidden at startup, auto-appears when `/analyze` (or the `analyze_session` tool) runs. Win-rate bar chart, turns/retries chart, dominant-strategies and intent-rates lists. Charts via **Chart.js CDN** (`cdn.jsdelivr.net/npm/chart.js@4.4.7`); text fallback when offline.
- Chat input → LLM assistant / REPL commands
- Game input → `process_human_move()` in active Lua script
- Approval modals for `eval_lua`, input modals for `ask_clarification`
- Shutdown overlay when server process exits

### Output helpers

Never use `std::cout`/`printf` for user-visible output. Always use:
- `nc_out(text)` — chat panel (or stdout in `--no-web` mode)
- `nc_err(text)` — same, styled as error

### Web threading model

- **Crow threads**: handle HTTP requests, push jobs to `g_web.jobs` queue
- **Main thread**: `g_web.wait_job()` blocks → processes chat/game jobs → pushes results to `g_web.messages`
- **Browser**: polls `/api/poll?since=N` every 600ms to receive messages
- `g_web.processing` bool: `true` while main thread runs LLM call; `false` while idle or waiting for user input
- `g_web.wait_input(q)` / `g_web.wait_approval(desc)`: set `processing=false` while blocking for user, `true` after

### Key globals

```cpp
WebState g_web;          // message queue, job queue, approval flow, board state
GameSession g_game;      // interactive game — main thread only
SandboxSession g_sandbox;// assistant Lua sandbox
SimRunner g_sim;         // background batch sim thread
```

### WebState API

```cpp
g_web.push_chat(text, is_error, agent)  // append to chat panel
g_web.push_game_log(text)               // append to game log
g_web.set_board(content)                // raw text board (textContent) — clears subpanels
g_web.set_board_html(html)              // HTML board (innerHTML) — clears subpanels
g_web.set_board_panels(panels_json, flat_raw) // structured subpanels [{title,content}] + flat fallback
g_web.set_board_renderer(js)            // send JS renderer to browser (eval'd once, runs forever)
g_web.clear_board_renderer()            // clear renderer, back to raw
g_web.set_title(title)                  // update game panel title
g_web.set_analysis(json_str)            // store /analyze JSON, show analysis panel, signal browsers
g_web.get_analysis()                    // last analysis JSON ("" if none)
g_web.analysis_visible                  // atomic — analysis panel visibility
g_web.set_doc_path(p) / get_doc_path()  // current_doc_path accessors (game_mtx-guarded)
g_web.push_job(type, input)             // enqueue "chat" or "game" job
g_web.wait_job(out_type, out_input)     // blocks until job available
g_web.wait_approval(description)        // blocks until browser POSTs /api/approve
g_web.wait_input(question)              // blocks until browser POSTs /api/input
g_web.poll_json(since)                  // JSON for /api/poll response (incl. analysis_visible)
g_web.game_state_json()                 // JSON for /api/game_state response (incl. panels array)
```

### Crow routes

| Route | Method | Description |
|-------|--------|-------------|
| `/` | GET | Serve embedded HTML/CSS/JS (`MEEPLE_WEB_PAGE`) |
| `/api/poll?since=N` | GET | New messages + processing state + game/analysis visibility |
| `/api/game_state` | GET | Current board, title, renderer JS, structured `panels` array |
| `/api/analysis` | GET | Structured stats from last `/analyze` (`{"available":false}` if none) |
| `/api/chat` | POST | Enqueue chat job (echoes user message immediately) |
| `/api/game_input` | POST | Enqueue game move job |
| `/api/approve` | POST | Resolve pending approval modal |
| `/api/input` | POST | Resolve pending input modal |
| `/api/cancel` | POST | Cancel in-flight LLM call (or running sim when idle) |
| `/api/close_panel` | POST | Hide game panel, clear doc/renderer state |
| `/api/close_analysis` | POST | Hide analysis panel |
| `/api/refresh_doc` | POST | Re-read currently viewed document |

`/api/analysis` JSON: `{available, game, files, total_games, avg_turns, players:[{id, wins, win_pct, turns, avg_turns_per_game, retries, retry_pct, avg_score?, dominant?}], dominant:[string], intents:[{name, rates:{pid:pct}}], error_categories:[{player, categories:{cat:count}}], thoughts:[string]}`

`#define CROW_MAIN` must appear exactly once, before `<crow/crow_all.h>`, in `main.cpp` only (not in headers).

Crow signal handling is disabled via `.signal_clear()` so our `std::signal(SIGINT, ...)` handler works.

## Board renderer (`/display` system)

`/display` generates a JS renderer once via LLM. The browser evals it and applies it client-side on every board update — no LLM call per turn.

```
/display                     # toggle (OFF→generate renderer; ON→clear, back to raw)
/display save [name]         # save renderer JS to scripts/renderers/<script>_<name>.js
/display load <name>         # load saved renderer (zero LLM cost)
/display list                # list saved renderers for current game
/display refine <instr>      # LLM modifies current renderer (e.g. "add letter on tiles")
```

Renderer is a JS arrow function: `(raw) => htmlString`. Browser stores it in `boardRenderer` variable.
Board DOM is only updated when content changes (cache key prevents flicker).

**State management:**
- `g_cfg.llm_render_game` — NOT persisted to settings (resets to `false` on startup)
- Reset to `false` on: game quit, new sim start
- `g_web.game_board_renderer_js` — stored for late-joining browsers (sent via `/api/game_state`)

## Multi-agent system

Six agents, each with its own system prompt. Orchestrator routes user input.

| Agent | Label | Role |
|-------|-------|------|
| ORCHESTRATOR | `[ORCHESTRATOR]` | Routes input, synthesizes responses |
| MECHANIC | `[MECHANIC]` | Board game mechanics knowledge, design suggestions |
| CODER | `[CODER]` | Writes/modifies Lua scripts — only agent that touches code |
| SIM_DIRECTOR | `[SIM]` | Configures player configs, launches simulation loop |
| BALANCE | `[BALANCE]` | Statistical analysis of JSONL logs |
| PLAYTESTER | `[PLAYTESTER]` | Qualitative feedback from simulation logs |

Direct invoke with `@mechanic`, `@coder`, `@balance`, etc.

### MECHANIC — design frameworks

The MECHANIC system prompt embeds four frameworks and instructs the agent to structure
every design answer with them (not freeform suggestion lists):

1. **MDA** — trace each proposal Mechanics → Dynamics → Aesthetics ("rule X → players do Y → feels like Z")
2. **Core loop** — identify the repeating cycle (acquire → build → score → reset), its length, anti-monotony devices, and the game-end trigger
3. **Economy balance** — map resources as sources/sinks/converters; check inflation, late-game sink relevance, dominant conversion chains
4. **Player agency checklist** — meaningful choices, catch-up mechanics, counterplay, decision pacing, kingmaking avoidance, input-vs-output randomness

Responses end with 1-3 concrete recommendations implementable by CODER.

### CODER — self-validation (`validate_script` tool)

CODER has a `validate_script(path)` tool: loads the script in a fresh Lua state and runs
`get_game_info()` → `generate_initial_state(2)` → `get_status_for_ai()` → `is_game_over()`
in dependency order, checking return types (table/string/boolean). Returns per-function
`ok` / `missing` / `error: …`.

The CODER prompt makes this **mandatory** before presenting any script: on failure it must
fix and re-validate (max 2 fix attempts) before surfacing the error, and every final reply
ends with a validation report line:

```
Validated: get_game_info ✓, generate_initial_state ✓, get_status_for_ai ✓, is_game_over ✓
```

### Guided design pipeline (`/design`, `@design`)

Structured end-to-end flow: **concept → mechanics → prototype → simulate → analyze → rulebook**.

| Phase | Agent | What happens |
|-------|-------|--------------|
| concept | MECHANIC | 5-question interview (input modals), synthesizes GDD summary |
| mechanics | MECHANIC | proposes core loop + 3 key mechanics from the GDD (framework-structured) |
| prototype | CODER | generates full Lua script from the GDD (tool loop + validate_script) |
| simulate | SIM_DIRECTOR | 10-game batch, auto-selects first two AI profiles (mirror match if only one) |
| analyze | BALANCE + PLAYTESTER | joint report via the standard `/analyze` path |
| rulebook | MECHANIC | writes the player-facing rulebook → `<game>_rules.md`, opens it in the doc panel |

- Phases run sequentially; after each phase a confirmation gate asks `y` (continue) / `n` (pause) / `skip` (skip next phase).
- `simulate` launches the batch in background and pauses the pipeline; `analyze` refuses to run while the sim is still in progress — rerun `/design` when it completes.
- Commands: `/design` (start/resume) · `/design skip` (skip current phase) · `/design status` · `/design reset`. `@design` is an alias.
- State: `g_design_flow` (`{active, completed, phase, gdd}`) in main.cpp persists across REPL turns (not across restarts). On completion the GDD is **retained** (`completed=true`) for `/rules` and iteration.
- **Restart guard**: `/design` after a completed pipeline asks "Start a NEW design from scratch? (y/n)" instead of silently restarting. `/design reset` wipes unconditionally.
- The orchestrator can trigger it from natural language via the `start_design_pipeline` tool (deferred to REPL top level via `g_pending_design`, same pattern as `g_pending_sim` / `g_pending_interview`).
- The `simulate` phase requires at least one AI profile; it pauses with instructions if none configured.
- The `prototype` phase sets `active_script` to the newest `.lua` in scripts/ if CODER's write didn't set it.

### Rulebook generation (`/rules`, `write_rulebook` tool)

`generate_rulebook()` (main.cpp): MECHANIC writes a complete player-facing Markdown rulebook
for the **active script**. The Lua implementation is the source of truth (rules described
as coded); the pipeline GDD, when present, adds intent/flavor. Output saved as
`<script_base>_rules.md` in the project folder and auto-opened in the document panel.
Triggered by: `/rules` command, the orchestrator `write_rulebook` tool (natural language:
"scrivi il regolamento"), or the final pipeline phase. Requires an active script.

## AI Profiles (named AI configurations)

Sim players are configured via **named profiles** — completely separate from the design LLM.

```
/profiles                              # list all profiles
/profile add gemini openrouter google/gemini-2.0-flash-exp
/profile add haiku claude claude-haiku-4-5-20251001
/profile add local ollama llama3.2
/profile del gemini                    # remove
```

Profiles stored in `meeple_settings.json` under `"ai_profiles"`.

`/sim` uses profile names only:
```
/sim p1:human p2:gemini
/sim 50 p1:gemini p2:haiku
```

The orchestrator uses profiles via `launch_sim` tool. `design_provider`/`design_model` NEVER used as sim player fallback.

### Interactive vs batch sim (`launch_sim` tool)

- **has_human or num_games==1** → `run_simulation()` runs **synchronously** inside the tool executor, so game state is available when the orchestrator generates its reply. Game loads into `g_game`.
- **AI-only, N>1** → deferred via `g_pending_sim`, runs as background thread after tool loop exits.

### Profile helpers

```cpp
std::vector<const AiProfile*> find_profiles(const std::string& name_in);
std::string resolve_profile_to_player(const std::string& profile_name, PlayerCfg& out);
```

### Orchestrator tools (profile management)

| Tool | Description |
|------|-------------|
| `list_ai_profiles` | List all named profiles |
| `add_ai_profile` | Add profile (name, provider, model, optional url) |
| `del_ai_profile` | Remove profile by name |

## Debug logging

```
/debug              # toggle ON (appends to meeple_debug.log)
/debug off          # turn off
/debug /path/file   # custom log path
```

Implementation: `dlog(cat, msg)` static function, `g_debug` bool, `g_debug_path` string.

## Settings

`/set <key> <value>` — persisted to `meeple_settings.json`.

| Key | Description |
|-----|-------------|
| `provider` | Design LLM provider: ollama/gemini/openai/claude/openrouter |
| `model` | Design LLM model |
| `ollama_model` / `ollama_url` | Ollama config |
| `gemini_key` / `gemini_model` | Gemini API |
| `openai_key` / `openai_model` / `openai_url` | OpenAI / compatible |
| `claude_key` / `claude_model` | Anthropic Claude |
| `or_key` / `or_model` | OpenRouter |
| `brave_key` | Brave Search (optional; DuckDuckGo fallback) |
| `scripts_path` | Lua scripts directory |
| `sessions_path` | JSONL session log directory |

Note: `llm_render_game` is NOT persisted (renderer is session-specific).

## Lua script interface

Every game script MUST implement:

```lua
get_game_info()                       -- {name, description, min_players, max_players}
generate_initial_state(n_players)     -- initialize game state
get_system_prompt()                   -- strategy guidelines for LLM players
get_status_for_ai()                   -- formatted string of current state (hand, board, scores)
get_user_prompt(player_id, state_str) -- per-turn prompt; state_str is STRING from get_status_for_ai()
get_json_schema()                     -- LLM response schema (ollama format)
process_ai_move(response_json)        -- validate + apply move, return {success, error}
process_human_move(input)             -- for human turns
is_game_over()                        -- bool
get_winner()                          -- player_id or nil
get_state_snapshot()                  -- serialize full state to string (json.encode)
restore_state(snapshot)               -- deserialize, return {success, error}
get_balance_metrics()                 -- {win_counts, avg_turns, dominant_cards, ...}
```

**CRITICAL — `get_status_for_ai` / `get_user_prompt` contract:**
The engine calls `get_status_for_ai()` first, then passes its return value as `state_str` to `get_user_prompt`. `state_str` is a **plain string** — NOT a Lua table. Correct pattern:
```lua
function get_status_for_ai()
    local lines = {}
    -- add hand of active player, board state, scores, etc.
    return table.concat(lines, "\n")
end
function get_user_prompt(player_id, state_str)
    return state_str .. "\n\nMake your move."
end
```

Optional but strongly recommended:
```lua
get_display_state()     -- human-readable board state (used by /display renderer)
get_active_player()     -- {id, name, type} — type must be "HUMAN" or "AI"
get_display_panels()    -- array of {title, content} for game panel subpanels
```

`get_display_panels()` drives the web UI: when implemented, each entry renders
as a collapsible section in the game panel (open/closed state persists across
updates). When absent, the UI falls back to the flat `get_display_state()` text.
An active `/display` LLM renderer takes precedence over subpanels.

`get_active_player()` is required for human-vs-AI games.

Planned (v2 — needed for NanDECK/TTS export):
```lua
get_card_definitions()             -- array of {name, cost, effect, type, power, ...}
get_board_definition()             -- {zones, connections, layout_ascii, ...}
```

## Session logs (JSONL)

Each game turn saved to `sessions/<script>_<timestamp>.jsonl`:

```json
{"game": 1, "turn": 3, "player_id": "p1", "provider": "ollama", "model": "llama3.2",
 "prompt": "...", "response": "...", "accepted": true, "retry": 0,
 "state_after": "...", "timestamp": "2026-06-05T10:00:00Z"}
```

## Orchestrator tools (full list)

| Tool | Description |
|------|-------------|
| `ask_clarification` | Ask user a question (sets processing=false while waiting) |
| `start_design_pipeline` | Start/resume the guided design pipeline (deferred via `g_pending_design`) |
| `write_rulebook` | Generate player-facing rulebook from active script → `<game>_rules.md`, opens doc panel |
| `list_ai_profiles` | List named AI profiles |
| `add_ai_profile` | Add a named AI profile |
| `del_ai_profile` | Remove a profile by name |
| `launch_sim` | Launch game simulation — interactive runs synchronously, batch deferred |
| `load_game` | Load a Lua script into the interactive game session |
| `game_state` | Read current game state snapshot |
| `game_display` | Refresh game panel display |
| `game_next_turn` | Advance one AI turn |
| `human_move` | Submit human move (AI turns auto-advance after) |
| `eval_lua` | Execute Lua in live game state (requires user approval modal) |
| `sandbox_eval` | Execute Lua in isolated sandbox |
| `game_save` | Save game state to file |
| `game_quit` | End game session, hide game panel, reset display mode |
| `sim_status` | Check background batch simulation status |
| `toggle_display_mode` | Toggle raw/LLM-rendered game display |
| `web_search` | Web search (DuckDuckGo or Brave) |

## Reference scripts

- `scripts/azul_logic.lua` — full working example (Azul board game)
- `scripts/7wd_logic.lua` — 7 Wonders Duel example
- `scripts/lib/json.lua` — pure Lua JSON
- `scripts/lib/json_repair.lua` — auto-repair malformed LLM JSON
  - `local jr = require("json_repair")` → module table
  - `jr.repair(str)` → repaired JSON string or nil+err  *(use before `json.decode`)*
  - `jr.safe_decode(str)` → data, was_repaired, err  *(parse + repair in one call)*
- `scripts/renderers/` — saved JS board renderers (per game, named by user)

## Knowledge base

- `knowledge/boardgame_knowledge.jsonl` — 571 entries (534 Goblinpedia + 37 boardgamedesignlab.com)
- BM25 search via `kb::query_context()` in `src/knowledge.h` (k1=1.5, b=0.75, title weighted 3×)
- Injected into MECHANIC agent context on every query

## Design decisions

- **Web UI**: Crow HTTP server, browser at localhost:8080. No ncurses. Output via `nc_out()`/`nc_err()` helpers routing to `g_web.push_chat()`.
- **Lua for all game logic**: C++ only orchestrates, never encodes game rules.
- **CODER agent exclusive**: no other agent writes Lua directly.
- **JSONL audit trail**: every simulation turn logged for reproducibility.
- **Multi-provider**: same game script runs against any LLM provider.
- **AI profiles**: sim player identity is a named profile, completely separate from the design LLM config.
- **Agent routing**: orchestrator decides; user can bypass with `@agent` prefix.
- **Board renderer**: LLM generates JS once per game; browser applies it client-side every update.
- **`processing` flag**: controls "thinking" indicator. Set true before LLM call, false after. `wait_input`/`wait_approval` set false while blocking for user, true after.
- **Interactive sim synchronous**: `launch_sim` with human player runs `run_simulation()` synchronously so orchestrator can read real game state before replying.

## Known invariants & gotchas

Non-obvious constraints a future change can silently violate. (The 2026-06 review fixed the bugs behind most of these — the constraints still hold for new code.)

- **`src/game_engine.h` and `src/balance_stats.h` do not exist.** The sim loop (`run_simulation`), stats (`compute_stats`), and analysis pipeline all live in `src/main.cpp`. The architecture table above is aspirational for those two rows.
- **Batch sim thread MUST clear `g_sim.running` on every exit path.** A `RunGuard` RAII struct at the top of the thread lambda handles this — do not remove it, and do not add exit paths that bypass it (a leaked `running=true` permanently blocks all future sims).
- **Never mutate global provider config per-call.** `llm_call` resolves custom URLs into per-call locals and passes them down to `ollama_query`/`openai_query` (extra `base_url` param); `ollama_query` builds a local `Ollama client(url)` instead of `ollama::setServerURL`. The batch sim thread and the main thread call `llm_call` concurrently — any new provider plumbing must follow the same pattern. Residual: `/set` during a running sim still races on key/model globals.
- **Sim cancellation is `g_sim.cancel`, not `g_cancel_requested`.** The REPL resets `g_cancel_requested=false` on every user input, so the batch loop must never depend on it for loop-break decisions. `/api/cancel`: cancels the chat LLM if `processing`, else targets the running sim. A chat cancel can still abort the sim's in-flight curl call (shared curl callback flag) — the sim treats that as a retryable move failure.
- **`GameSession::exec` / `SandboxSession::exec` rebind Lua `print` to a closure over a stack-local** — they MUST call `restore_safe_print()` before returning (they do). Any new capturing `set_function` on a long-lived `sol::state` has the same dangling hazard.
- **The design LLM is NEVER a sim-player fallback.** `resolve_player` no longer falls back to `design_provider`; both call sites (batch loop, `game_advance_turn_direct`) error out when an AI player has no provider config. Keep that guard if adding new turn-execution paths — `load_game` alone leaves `g_game.players` empty.
- **Session restore needs a turn record with `state_after`.** `load_session_from_jsonl` picks the last such record (header/`game_end` lines have none). Interactive `/resume` restores via the interactive branch of `run_simulation`; a fully completed session has nothing mid-game to restore and falls back to a fresh start.
- **Tool-loop force-final iteration must keep `tools` in the request body.** OpenAI rejects `tool_choice` without `tools`; Anthropic rejects conversations containing `tool_use`/`tool_result` blocks when `tools` is absent. Force-final = `tool_choice:"none"` (OpenAI) / `{"type":"none"}` (Claude) WITH tools still defined.
- **All Lua block scanning goes through `lua_function_end()`** (main.cpp). Keyword accounting is subtle: `function`/`if`/`repeat` open; `for`/`while` open but their `do` must NOT be counted again; standalone `do` opens; `then`/`else`/`elseif` never count; strings and comments must be skipped. Do not write a second ad-hoc scanner.
- **Non-atomic `WebState` fields touched by Crow routes need `game_mtx`.** `current_doc_path` is private behind `set_doc_path()`/`get_doc_path()` — use those, never the field. Same rule for any new shared string/struct in `WebState`.
- **Every AI auto-advance loop needs the 50-turn safety cap** (`human_move` tool and `process_game_input` both have it). A script that never yields a human turn would otherwise hang the main thread.
- **The no-tool LAUNCH_SIM fallback prompt (Ollama/Gemini) and the `launch_sim` executor schema must stay in sync.** Both now use `{"id","profile"}` players; the executor treats a legacy `type` field as a profile name lookup.
- **Command dispatch requires exact match or trailing space** (`input == "/cmd" || rfind("/cmd ", 0) == 0`). Plain `rfind(cmd, 0)` makes `/sim` swallow `/simulate`.
- **All human-move paths snapshot before `process_human_move` and restore on failure** (terminal loop, game panel, `human_move` tool). Scripts may mutate state before validating — keep the snapshot when adding new move paths.
- **Any LLM-supplied string interpolated into a shell command must go through `sh_quote()`** (grep tools, `pdftotext`). Double quotes are NOT enough (`$(...)` still expands).
- **Settings JSON keys differ from `/set` keys**: `/set or_key` persists as `"openrouter_key"` (not `"or_key"`) in `meeple_settings.json`.
- **`g_debug` defaults to `true`** — `meeple_debug.log` is written from first launch, regardless of `/debug`.
- **Every JSONL turn record embeds the full chat history**, so session files grow O(turns²). `/sim 50` of a long game produces very large logs.
- **Shutdown:** the SIGINT handler only sets flags + notifies the job CV (no `std::exit`); `main()` joins the sim thread before `curl_global_cleanup`. Keep teardown in `main()`, never in the signal handler.

## Planned features (roadmap)

### v1.1 — BGG integration
- `/bgg search <name>` — fetch game info + mechanics from BGG XML API v2 (no API key required)
- `/bgg collection <username>` — fetch user's owned/rated games
- Feed results into MECHANIC agent context

### v1.2 — Reference folder (`--ref <dir>`)
RAG on local files for MECHANIC agent context.
- `.txt` `.md` — direct read
- `.pdf` — via `pdftotext` or libpoppler
- `.docx` `.pptx` — ZIP/XML parser (no external deps)
- Images — LLM vision if provider supports it

### v2 — Export integrations
- **Tabletop Simulator**: `@coder export tts` → `SaveState.json` + TTS Lua from game script
- **NanDECK**: `@coder export nandeck` → `.nde` script from `get_card_definitions()`
- Both require `get_card_definitions()` and `get_board_definition()` in script

### v3
- Component.Studio (if they open API)
- PPTX card image extraction via LLM vision

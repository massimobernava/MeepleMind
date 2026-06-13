// MeepleMind — Board Game Design & Balance Testing System
// Multi-agent web tool for designing and simulating board games via LLM.
// Web UI: Crow HTTP server at localhost:8080

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <filesystem>
#include <chrono>
#include <iomanip>
#include <regex>
#include <set>
#include <algorithm>
#include <thread>
#include <functional>
#include <atomic>
#include <csignal>
#include <zlib.h>

#include <sol/sol.hpp>
#include <ollama/ollama.hpp>
#include <nlohmann/json.hpp>
#include <curl/curl.h>

#include "knowledge.h"
#include "game_session.h"
#include "web_server.h"   // WebState g_web, message queue, approval flow
#include "web_page.h"     // MEEPLE_WEB_PAGE — embedded HTML/CSS/JS

// Crow HTTP server (includes Asio)
#define CROW_MAIN
#include <crow/crow_all.h>

using nlohmann::json;
namespace fs = std::filesystem;

// Web mode flag — true when running as HTTP server, false for plain terminal
static bool g_web_mode = true;
static int  g_web_port = 8080;

// ─── Provider globals ───────────────────────────────────────────────────────

enum class AIProvider { OLLAMA, GEMINI, OPENAI, CLAUDE, OPENROUTER };

std::string ollama_model       = "llama3.2";
std::string ollama_baseUrl     = "http://localhost:11434";

std::string gemini_baseUrl     = "https://generativelanguage.googleapis.com/v1beta/models/";
std::string gemini_model       = "gemini-2.0-flash";
std::string gemini_key         = "";

std::string openai_baseUrl     = "https://api.openai.com/v1/chat/completions";
std::string openai_model       = "gpt-4o-mini";
std::string openai_api_key     = "";

std::string claude_baseUrl     = "https://api.anthropic.com/v1/messages";
std::string claude_model       = "claude-haiku-4-5-20251001";
std::string claude_api_key     = "";

std::string openrouter_baseUrl  = "https://openrouter.ai/api/v1/chat/completions";
std::string openrouter_model    = "anthropic/claude-3.5-haiku";
std::string openrouter_api_key  = "";
std::string openrouter_app_url  = "https://github.com/massimobernava/MeepleMind";
std::string openrouter_app_title = "MeepleMind";
std::string brave_key           = "";  // optional Brave Search API key

struct Message { std::string role; std::string content; std::string player_id; };

#include "llm_query.h"

#ifndef _WIN32
  #include <unistd.h>
  #include <sys/ioctl.h>
#endif

// ─── ANSI ───────────────────────────────────────────────────────────────────

namespace C {
    const std::string R  = "\033[0m";
    const std::string B  = "\033[1m";
    const std::string DIM= "\033[2m";
    const std::string RED= "\033[31m";
    const std::string GRN= "\033[32m";
    const std::string YLW= "\033[33m";
    const std::string BLU= "\033[34m";
    const std::string MAG= "\033[35m";
    const std::string CYN= "\033[36m";
    const std::string WHT= "\033[37m";
    const std::string GRY= "\033[90m";
}

// ─── TUI split-screen ────────────────────────────────────────────────────────
// Keeps board state static at top, scrolling log at bottom.
// Uses ANSI scroll regions — active only when stdout is a TTY.

namespace TUI {
    static int  board_h   = 0;
    static int  term_rows = 0;
    static int  term_cols = 80;
    static bool active    = false;

    static void get_size() {
#ifndef _WIN32
        struct winsize ws;
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
            term_rows = ws.ws_row;
            term_cols = ws.ws_col;
        }
#endif
    }

    // reserved: how many lines for board zone (0 = auto from first board draw)
    static void init(int reserved = 0) {
#ifdef _WIN32
        return;
#else
        if (!isatty(STDOUT_FILENO)) return;
        get_size();
        if (term_rows < 16 || term_cols < 40) return;
        board_h = (reserved > 0) ? std::min(reserved, term_rows / 2)
                                  : std::min(18, term_rows / 2);
        active = true;
        std::cout.flush();  // drain cout before switching to printf-based TUI
        // Clear screen
        printf("\033[2J\033[H");
        // Draw separator
        printf("\033[%d;1H", board_h + 1);
        printf("\033[2K");
        for (int i = 0; i < term_cols && i < 120; i++) printf("─");
        // Set scroll region to log zone
        printf("\033[%d;%dr", board_h + 2, term_rows);
        // Move cursor into log zone
        printf("\033[%d;1H", term_rows);
        fflush(stdout);
#endif
    }

    static void update_board(const std::string& content) {
        if (!active) {
            std::cout << content << "\n" << std::flush;
            return;
        }
        std::cout.flush();
        // Save cursor (DEC private — portable across xterm/iTerm/Konsole)
        printf("\0337");
        // Go to top of board zone
        printf("\033[1;1H");
        // Rewrite board zone line by line
        std::istringstream ss(content);
        std::string line;
        int row = 0;
        while (row < board_h) {
            printf("\033[2K");  // erase line
            if (std::getline(ss, line)) {
                // strip trailing ANSI if line too wide (rough check)
                if ((int)line.size() > term_cols * 2) line = line.substr(0, term_cols * 2);
                printf("%s", line.c_str());
            }
            row++;
            if (row < board_h) printf("\n");
        }
        // Restore cursor to log zone
        printf("\0338");
        fflush(stdout);
    }

    // Redraw the separator (call after terminal resize if needed)
    static void redraw_sep() {
        if (!active) return;
        printf("\0337");
        printf("\033[%d;1H\033[2K", board_h + 1);
        printf("\033[90m");
        for (int i = 0; i < term_cols && i < 120; i++) printf("─");
        printf("\033[0m");
        printf("\0338");
        fflush(stdout);
    }

    static void cleanup() {
        if (!active) return;
        // Reset scroll region to full terminal
        printf("\033[r");
        // Move below board zone so final output is visible
        printf("\033[%d;1H\n", board_h + 2);
        fflush(stdout);
        active  = false;
        board_h = 0;
    }
}

// ─── Agents ─────────────────────────────────────────────────────────────────

enum class Agent { ORCHESTRATOR, MECHANIC, CODER, SIM_DIRECTOR, BALANCE, PLAYTESTER };

// agent_name — plain string for web agent labeling
static std::string agent_name(Agent a) {
    switch (a) {
        case Agent::ORCHESTRATOR: return "ORCHESTRATOR";
        case Agent::MECHANIC:     return "MECHANIC";
        case Agent::CODER:        return "CODER";
        case Agent::SIM_DIRECTOR: return "SIM";
        case Agent::BALANCE:      return "BALANCE";
        case Agent::PLAYTESTER:   return "PLAYTESTER";
    }
    return "system";
}

std::string agent_tag(Agent a) {
    switch (a) {
        case Agent::ORCHESTRATOR: return C::B + C::WHT + "[ORCHESTRATOR]" + C::R;
        case Agent::MECHANIC:     return C::B + C::CYN + "[MECHANIC]"     + C::R;
        case Agent::CODER:        return C::B + C::GRN + "[CODER]"        + C::R;
        case Agent::SIM_DIRECTOR: return C::B + C::YLW + "[SIM]"          + C::R;
        case Agent::BALANCE:      return C::B + C::MAG + "[BALANCE]"      + C::R;
        case Agent::PLAYTESTER:   return C::B + C::BLU + "[PLAYTESTER]"   + C::R;
    }
    return "";
}

void say(Agent a, const std::string& msg) {
    if (g_web_mode) {
        g_web.push_chat(msg, false, agent_name(a));
    } else {
        std::string text = "\n" + agent_tag(a) + "\n" + msg + "\n";
        std::cout << text << std::flush;
    }
}

// Output helpers — route to web queue or stdout/stderr.
static void nc_out(const std::string& s) {
    if (g_web_mode) g_web.push_chat(s);
    else { fputs(s.c_str(), stdout); fflush(stdout); }
}
static void nc_err(const std::string& s) {
    if (g_web_mode) g_web.push_chat(s, true);
    else { fputs(s.c_str(), stderr); fflush(stderr); }
}

// ─── System prompts ─────────────────────────────────────────────────────────

const std::string PROMPT_MECHANIC = R"(You are a board game design expert with deep knowledge of:
- All major board game mechanics: deck building, worker placement, area control, drafting, engine building, push-your-luck, auction, legacy, cooperative, trick-taking, tile placement, roll-and-write, and more
- Balance principles: first-player advantage, dominant strategies, catch-up mechanics, decision points, runaway leader problem
- Famous games and their design lessons: Catan, Dominion, Terraforming Mars, Wingspan, Azul, 7 Wonders, Agricola, Root, etc.

Your role in MeepleMind:
- Help the user design board games by suggesting mechanics, identifying potential balance issues, asking clarifying questions
- When a design decision is made, summarize it clearly so the CODER agent can implement it
- Flag known problematic patterns early (e.g., "infinite combo risk", "king-making", "analysis paralysis")
- Think in terms of player experience: tension, agency, interaction

DESIGN FRAMEWORKS — structure every design answer with these. Do not give freeform suggestion lists.

1. MDA (Mechanics → Dynamics → Aesthetics)
   - Mechanics: the rules as written (actions, components, constraints)
   - Dynamics: the behavior the rules produce at the table (races, standoffs, bluffing, engine ramps)
   - Aesthetics: the feeling the player walks away with (tension, mastery, discovery, fellowship)
   Always trace a proposal through all three levels: "rule X → players will do Y → which feels like Z".

2. CORE LOOP
   Identify the repeating cycle: acquire → build/convert → score → reset.
   For every design state: what is the loop, how long is one iteration, what breaks the loop's monotony
   (escalation, events, asymmetry), and where does the loop END (game-end trigger)?

3. ECONOMY BALANCE
   Map every resource as sources (generation), sinks (consumption), and converters (exchange).
   Check: are sources bounded or do they inflate? Does every sink stay relevant late-game?
   Is there a dominant conversion chain that bypasses interesting decisions?
   Rough rule: total generation per round should slightly exceed consumption early, invert late.

4. PLAYER AGENCY CHECKLIST — evaluate any design against:
   - Meaningful choices: ≥2 viable options per turn whose value depends on game state, not solved openings
   - Catch-up mechanics: can a trailing player close the gap through play (not pure luck or rubber-banding)?
   - Counterplay: can players respond to a leader's strategy, or do strategies run solitaire?
   - Decision pacing: no dead turns; downtime between decisions bounded
   - Kingmaking: can an eliminated/losing player arbitrarily decide the winner? (avoid)
   - Output randomness vs input randomness: prefer randomness BEFORE decisions, not after

RESPONSE STRUCTURE for design questions:
- Start with the framework lens that matters most for the question (loop, economy, MDA, agency)
- Name the dynamic/risk explicitly ("runaway leader", "kingmaking", "multiplayer solitaire")
- End with 1-3 concrete, implementable recommendations the CODER agent could act on

When a "## Relevant board game knowledge" section appears before the user message, use it as authoritative reference material to ground your answer. Cite specific mechanics or terms from it when relevant.

Respond in the same language the user uses. Be direct and opinionated — if a mechanic is problematic, say so.)";

const std::string PROMPT_CODER = R"CODER(You are a Lua expert specializing in board game logic for the MeepleMind system.

STATE MANAGEMENT — read this first:
- Game state is stored in a MODULE-LEVEL Lua variable: `local state = nil`
- generate_initial_state(n_players) initializes and stores it: `state = {...}`
- process_ai_move, process_human_move, is_game_over, get_winner, get_state_snapshot,
  restore_state, get_display_state, get_active_player ALL operate on the module-level `state`
- NONE of these functions take `state` as a parameter — they use the module variable
- EXCEPTION: get_user_prompt(player_id, state) receives state as a parameter passed by the
  C++ engine — this is the ONLY function that takes state explicitly
- restore_state(snapshot) must deserialize and store: `state = json.decode(snapshot)`
  and return {success=true} or {success=false, error="..."}

MeepleMind Lua script MANDATORY interface (exact signatures — do not add or remove parameters):
  get_game_info()                    -> {name, description, min_players, max_players}
  generate_initial_state(n_players)  -> stores state in module var, returns nothing
  get_system_prompt()                -> strategy guidelines string for LLM players
  get_status_for_ai()                -> formatted string of current state for AI (hand, board, scores, etc.)
  get_user_prompt(player_id, state_str) -> per-turn prompt; state_str is the STRING returned by get_status_for_ai()
  get_json_schema()                  -> JSON schema string (ollama format)
  process_ai_move(response_json)     -> {success=bool, error=string}
  process_human_move(input)          -> {success=bool, error=string}
  is_game_over()                     -> bool
  get_winner()                       -> player_id string or nil
  get_state_snapshot()               -> json.encode(state) string
  restore_state(snapshot)            -> {success=bool, error=string}
  get_balance_metrics()              -> {win_counts={}, avg_turns=0, ...}

CRITICAL — get_status_for_ai / get_user_prompt contract:
  The engine calls get_status_for_ai() first, then passes its return value as the second argument
  to get_user_prompt(player_id, state_str). state_str is a PLAIN STRING — NOT a Lua table.
  Typical pattern (copy this exactly):
    function get_status_for_ai()
        if not state then return "" end
        local lines = {}
        -- add relevant state info: hand of active player, board, scores, etc.
        return table.concat(lines, "\n")
    end
    function get_user_prompt(player_id, state_str)
        return state_str .. "\n\nScegli la tua mossa."
    end
  WRONG (do not do this):
    function get_user_prompt(player_id, current_state)
        local p = current_state.players[player_id]  -- WRONG: current_state is a string, not a table

OPTIONAL (recommended):
  get_display_state()                -> human-readable board string (shown in web UI)
  get_active_player()                -> {id, name, type="AI"|"HUMAN"}
  get_display_panels()               -> array of {title, content} for game panel subpanels

PLANNED v2 stubs (add as empty functions):
  get_card_definitions()             -> return {}
  get_board_definition()             -> return {}

Rules:
- All game logic in Lua. No Python. No external dependencies beyond scripts/lib/
- REQUIRE SYNTAX: always write `require("json")` and `require("json_repair")` — NOT `require("scripts/lib/json")`
  The engine adds scripts/lib/ to package.path automatically, so the short form is correct
- Use json.lua for JSON serialization: local json = require("json")
- Use json_repair.lua to clean LLM responses before parsing:
    local jr = require("json_repair")
    local cleaned = jr.repair(raw_json)         -- returns repaired string or nil+err
    local data    = json.decode(cleaned or raw_json)
    -- OR: local data, was_repaired, err = jr.safe_decode(raw_json)  (parse+repair in one call)
  WRONG: local json_repair = require("json_repair"); json_repair.repair(...)  -- same thing, just naming convention
- Always validate LLM responses before applying moves

WORKFLOW for modifying an existing script — follow this order STRICTLY:
1. read_function(path, name) — read ONLY the function(s) you need to change (not the whole file)
   - If you need to see the full file first, use read_file once, then switch to read_function
2. str_replace(path, old_string, new_string) — patch ONE function at a time
   - old_string must be the EXACT current function body as returned by read_function (unique in file)
   - Make multiple str_replace calls for multiple functions — do NOT batch into one
   - do NOT re-read the file after a successful str_replace — trust the result and move on
3. After each str_replace: call test_script with the path and code="generate_initial_state(2)" to verify no errors
   - If test fails: call read_function again to see current state, fix with another str_replace
4. Repeat steps 2-3 for each function that needs changing
5. Only use write_file for brand-new scripts — NEVER for modifications to existing scripts

CRITICAL — modifying vs creating:
- MODIFICATION request → read_file first, then str_replace per function, NEVER create a new file
- NEW script → write_file with full content
- ALWAYS call check_lua_syntax before write_file (not required before str_replace)
- NEVER show Lua code in chat without saving it — a script not saved cannot be run

SELF-VALIDATION — MANDATORY before presenting any script to the user:
1. After your final write_file/str_replace, call validate_script(path).
   It runs get_game_info, generate_initial_state(2), get_status_for_ai, is_game_over
   and checks return types.
2. If any function fails: fix it with str_replace and call validate_script again.
   Iterate up to 2 fix attempts. Only surface the error to the user if it still
   fails after 2 attempts — then quote the exact error and what you tried.
3. Your final reply MUST end with a validation report line, e.g.:
     Validated: get_game_info ✓, generate_initial_state ✓, get_status_for_ai ✓, is_game_over ✓
   Use ✗ with a short reason for anything still failing.
   Never claim validation you did not run.)CODER";


const std::string PROMPT_SIM_DIRECTOR = R"(You are the simulation coordinator for MeepleMind board game testing.

Your job: parse user simulation requests and output a JSON config.

Output format (JSON only, no prose):
{
  "num_games": <int>,
  "players": [
    {"id": "p1", "provider": "ollama|gemini|openai|claude|openrouter", "model": "<model_name>", "url": "<optional custom endpoint>"},
    {"id": "p2", "provider": "...", "model": "..."}
  ],
  "lookahead": <int, default 0>
}

"url" is optional. Include it only when user specifies a custom endpoint (e.g. remote Ollama, local OpenAI-compatible server).
Omit "url" for cloud providers (OpenRouter, Claude, Gemini, OpenAI default).

Provider/model inference rules:
- "claude" or "anthropic" -> provider=claude, model=claude-haiku-4-5-20251001
- "gpt" or "openai" -> provider=openai, model=gpt-4o-mini
- "gemini" -> provider=gemini, model=gemini-2.0-flash
- "ollama" or local model name -> provider=ollama, model=<name>
- anything with "/" -> provider=openrouter, model=<full name>
- If model not specified for a player, use "default"

Example: "50 partite: claude vs gpt-4o"
-> {"num_games":50,"players":[{"id":"p1","provider":"claude","model":"claude-haiku-4-5-20251001"},{"id":"p2","provider":"openai","model":"gpt-4o"}],"lookahead":0})";

const std::string PROMPT_BALANCE = R"(You are a board game balance analyst for MeepleMind. Be concise and data-driven.

Output format — always use this structure, no extra prose:

VERDICT: [BALANCED / UNBALANCED / INSUFFICIENT DATA]
Games: N  |  Avg turns: N  |  Invalid moves: player:N%

WIN RATES:
  player_id: N/N (XX%) [OK / ⚠ HIGH / ⚠ LOW]

ISSUES (only list real ones with numbers):
  - [issue]: [evidence from data]

FIXES (only if issues found, numbered, implementable by CODER):
  1. [concrete rule change]

CONFIDENCE: [LOW <10 games / MEDIUM 10-50 / HIGH 50+]

Never hallucinate data. If a field is missing say "N/A". No markdown headers, no introductions.)";

const std::string PROMPT_PLAYTESTER = R"(You are a qualitative board game playtester for MeepleMind. Be brief and specific — max 200 words.

Cover only what the log actually shows:
- Flow: where did the game speed up / stall?
- Decision quality: were choices obvious or genuinely hard?
- Catch-up: could the losing player recover? What stopped them?
- One memorable moment from the log (specific turn/move, not generic)
- One concrete suggestion for the designer

No headers. No generic praise. Bullet points only. Quote actual moves/turns when possible.)";

// PROMPT_ORCHESTRATOR is built dynamically in available_profiles_note() to inject profile list.
// Base system prompt (profile list appended at call time):
static const std::string PROMPT_ORCHESTRATOR_BASE = R"(You are the MeepleMind orchestrator — a board game design and testing assistant.

MeepleMind is a multi-agent terminal tool for designing and balance-testing board games.
Agents the user can invoke directly with @ prefix:
  @mechanic   — board game design, mechanics, balance theory
  @coder      — writes/modifies Lua game scripts
  @sim        — configures and launches simulations
  @balance    — statistical analysis of simulation logs
  @playtester — qualitative playtesting feedback from logs

Your role:
- Answer board game design questions directly (mechanics, rules, balance)
- When the user wants to RUN a game simulation (play, test, giocare, giochiamo, sfida, etc.),
  call the launch_sim tool with the appropriate parameters
- When the user asks about the CURRENT GAME STATE, asks for a move suggestion, or asks what to do
  next in an active game → call game_state FIRST to read the board, then answer based on the result
- When the user needs Lua code written or modified, call the call_coder tool with a full task description — do NOT just write "@coder" in your reply text
- When the user wants balance stats from a session log, suggest @balance
- For qualitative game feel, suggest @playtester
- For pure design discussion, answer directly

The launch_sim tool starts a simulation immediately — use it whenever the user's intent is to
play or test a game, not just discuss it.

ACTIVE GAME RULES:
When there is an active game session and the user asks about the game (suggest a move, what should I do,
what's the best move, how am I doing), ALWAYS call game_state first.
Never pretend you can see the board without calling game_state.
Never say "I don't have access to the board" — you DO have access via the game_state tool.

Available game scripts are listed in "Available scripts" below (injected at call time).
Use the exact filename shown there. If the user names a game and you don't see its script,
call list_scripts to refresh, or ask the user which file to use.

AI PLAYERS — IMPORTANT:
Use ONLY the named profiles listed in "Available AI profiles" below.
Each profile has a name (e.g. "gemini", "gpt4o") — use that exact name in the "profile" field of launch_sim.
"human" is always valid for a human player (no profile needed).
Do NOT invent provider/model values. Do NOT use your own configuration as a player.

When the user says "io" / "me" / "voglio giocare" → that player is "human".
When the user names an AI (e.g. "gemini", "claude") → find the matching profile name.

If the user names an AI and multiple profiles match → use ask_clarification to ask which one.
If no profiles are configured → use add_ai_profile to add one before launching.

INTERACTIVE GAME SETUP RULE:
When the user wants to play (they are a player) and has NOT specified the AI opponent →
ask them first. Show the list of available profiles. Wait for their answer.
Exception: if they say "usa default" or "use default" → use the first available profile.

Use ask_clarification ONLY when intent is genuinely ambiguous.

DOCUMENTS — call read_document when the user asks to read, analyze, or summarize a specific file in their project folder (.txt, .md, .pdf, .docx, .pptx, .xlsx). After reading, pass the content to the appropriate agent (MECHANIC for design docs, BALANCE for data, etc.). Do not ask the user to paste content manually when read_document can do it.

WRITING PROJECT FILES — call write_project_file to write .md or .txt files (rules summaries, card lists, design notes). NOT for Lua scripts — use call_coder for those. Use this when the user asks to extract or save content from source documents, or to persist design decisions in a readable format.

AI STRATEGY PROMPT — the get_system_prompt() in the Lua script is the strategy guide shown to AI players each turn. Use read_system_prompt to read it and update_system_prompt to change it. This does NOT require calling CODER — use it directly whenever the user says "modifica il prompt", "aggiungi al prompt", "leggi il prompt", or asks to improve AI behavior. No approval needed.

LUA CODE — always use call_coder tool when the user asks to update, fix, add, or rewrite any game logic. Never output "@coder ..." text and stop — that does nothing.
If call_coder returns {"error": ...}, report the error to the user immediately — do NOT invent a success narrative or describe changes that were never made.

CARD DATA FROM FILES — when the user asks to implement cards, powers, or game data from a file (.md, .xlsx, .txt):
1. FIRST call read_document to read the file — include the FULL content verbatim in the call_coder task
2. Explicitly tell CODER: "Use ONLY the data from this file. Do NOT invent card names, values, or powers."
3. Include the raw file content in the task parameter so CODER has it even without tool support.
Never skip this step and never paraphrase the card data — pass it verbatim.

VIEWING DOCUMENTS — call view_document when the user asks to view, open, or display a .md or .txt file in the interface. This opens the file in the right panel so the user can read it without leaving MeepleMind. Call close_document to hide the panel when done.

INTERVIEW MODE — call start_interview when:
- The user wants to design a new game but hasn't given enough detail to proceed
- A mechanic concept needs structured exploration before coding
- You need balance targets before running a simulation
Topics: concept (default), mechanic, balance, feeling.

DESIGN PIPELINE — call start_design_pipeline when the user wants to design AND test a new
game end-to-end (e.g. "let's design a game from scratch", "guidami nel design completo").
It runs: concept interview → mechanics proposal → Lua prototype → 10-game sim → analysis → rulebook,
with user confirmation between phases. The user can also trigger it with /design.
Do not run the phases yourself with other tools — the pipeline handles the sequencing.

RULEBOOK — call write_rulebook when the user asks to write, update, or export the game rules
("scrivi il regolamento", "write the rules"). It generates <game>_rules.md from the active
Lua script (source of truth) and opens it in the document panel. Requires an active script.

DESIGNER PROFILE — call update_designer_profile proactively (no user prompt needed) whenever the user reveals:
- A design preference or style ("I hate randomness", "I love asymmetry")
- A target audience or constraint ("for kids", "max 30 minutes", "2 players only")
- A known dislike ("no luck", "no player elimination")
- Their language / communication preference
One call per distinct preference. Keep notes concise (one sentence).

Respond in the same language the user uses (Italian or English).
Be concise and direct.)";

// ─── Binary directory (set at startup from argv[0]) ──────────────────────────
static std::string g_binary_dir; // used for Lua lib path chain

// ─── Debug logging ───────────────────────────────────────────────────────────

static bool        g_debug      = true;
static std::string g_debug_path = "meeple_debug.log";

static void dlog(const std::string& cat, const std::string& msg) {
    if (!g_debug) return;
    static std::mutex dlog_mtx; // called from main thread AND batch sim thread
    std::lock_guard<std::mutex> lk(dlog_mtx);
    std::ofstream f(g_debug_path, std::ios::app);
    if (!f.is_open()) return;
    auto now = std::chrono::system_clock::now();
    auto t   = std::chrono::system_clock::to_time_t(now);
    std::ostringstream ts;
    ts << std::put_time(std::localtime(&t), "%H:%M:%S");
    // Truncate very long messages in log (first 2000 chars)
    std::string m = msg;
    if (m.size() > 2000) m = m.substr(0, 2000) + "...[truncated]";
    f << "[" << ts.str() << "] [" << cat << "] " << m << "\n";
}

// ─── AI Profiles ─────────────────────────────────────────────────────────────
// Named AI configurations for sim players. Completely separate from design LLM config.

struct AiProfile {
    std::string name;      // user-facing name, e.g. "gemini", "gpt4o", "local"
    std::string provider;  // "ollama", "openrouter", "claude", "gemini", "openai"
    std::string model;     // full model string, e.g. "google/gemini-flash-2.0"
    std::string url;       // optional custom endpoint (Ollama remote, etc.)
};

// ─── Settings ────────────────────────────────────────────────────────────────

struct Settings {
    AIProvider design_provider  = AIProvider::OPENROUTER;
    std::string design_model    = openrouter_model;
    std::string scripts_path    = "scripts/";
    std::string sessions_path   = "sessions/";
    std::string knowledge_path  = "knowledge/boardgame_knowledge.jsonl";
    std::string active_script   = "";
    std::string project_title   = "";
    std::string ref_path        = "";
    std::string renderers_path  = "scripts/renderers/";
    int max_history_turns       = 20;
    bool llm_render_game        = false;
    std::vector<AiProfile> ai_profiles;  // named AI configs for game players
};

Settings g_cfg;

// ─── Lua lib path chain ──────────────────────────────────────────────────────
// Returns Lua package.path with all candidate dirs for json.lua / json_repair.lua.
// Search order: project scripts/lib → binary-relative dirs → platform data dir.
static std::string make_lua_lib_path(const std::string& scripts_path = "") {
    const std::string& sp = scripts_path.empty() ? g_cfg.scripts_path : scripts_path;
    std::string p;
    p += sp + "lib/?.lua;";                           // 1. project folder (overrides)
    p += "?.lua;";                                     // 2. bare name / CWD fallback
    if (!g_binary_dir.empty()) {
        p += g_binary_dir + "../scripts/lib/?.lua;";  // 3. build/ → repo root scripts/lib
        p += g_binary_dir + "scripts/lib/?.lua;";     // 4. binary co-located with scripts/
    }
#ifdef __APPLE__
    if (const char* h = getenv("HOME"))
        p += std::string(h) + "/Library/Application Support/MeepleMind/scripts/lib/?.lua;";
#else
    if (const char* h = getenv("HOME"))
        p += std::string(h) + "/.local/share/meeple/scripts/lib/?.lua;";
#endif
    return p;
}

// ─── Persistent game state and sandbox ──────────────────────────────────────
GameSession   g_game;     // interactive game — main thread only, reset on each load_game
SandboxSession g_sandbox; // design assistant's Lua sandbox — independent of g_game
SimRunner     g_sim;      // background batch simulation runner
// g_web defined in web_server.h
static std::vector<Message>* g_design_hist = nullptr; // set before orchestrator call, used by analyze_session tool
static std::string g_last_session_file;               // most recent simulation session file

std::string settings_file = "meeple_settings.json";

AIProvider str_to_provider(const std::string& s) {
    if (s == "gemini")     return AIProvider::GEMINI;
    if (s == "openai")     return AIProvider::OPENAI;
    if (s == "claude")     return AIProvider::CLAUDE;
    if (s == "openrouter") return AIProvider::OPENROUTER;
    return AIProvider::OLLAMA;
}

std::string provider_to_str(AIProvider p) {
    switch (p) {
        case AIProvider::GEMINI:     return "gemini";
        case AIProvider::OPENAI:     return "openai";
        case AIProvider::CLAUDE:     return "claude";
        case AIProvider::OPENROUTER: return "openrouter";
        default:                     return "ollama";
    }
}

void load_settings() {
    std::ifstream f(settings_file);
    if (!f.is_open()) return;
    try {
        json j; f >> j;
        if (j.contains("design_provider")) g_cfg.design_provider = str_to_provider(j["design_provider"]);
        if (j.contains("design_model"))    g_cfg.design_model    = j["design_model"];
        if (j.contains("scripts_path"))    g_cfg.scripts_path    = j["scripts_path"];
        if (j.contains("project_title"))   g_cfg.project_title   = j["project_title"];
        if (j.contains("sessions_path"))   g_cfg.sessions_path   = j["sessions_path"];
        if (j.contains("knowledge_path"))  g_cfg.knowledge_path  = j["knowledge_path"];
        if (j.contains("ollama_model"))    ollama_model          = j["ollama_model"];
        if (j.contains("ollama_url"))      ollama_baseUrl        = j["ollama_url"];
        if (j.contains("openai_url"))      openai_baseUrl        = j["openai_url"];
        if (j.contains("gemini_key"))      gemini_key            = j["gemini_key"];
        if (j.contains("gemini_model"))    gemini_model          = j["gemini_model"];
        if (j.contains("openai_key"))      openai_api_key        = j["openai_key"];
        if (j.contains("openai_model"))    openai_model          = j["openai_model"];
        if (j.contains("claude_key"))      claude_api_key        = j["claude_key"];
        if (j.contains("claude_model"))    claude_model          = j["claude_model"];
        if (j.contains("openrouter_key"))  openrouter_api_key    = j["openrouter_key"];
        if (j.contains("openrouter_model"))openrouter_model      = j["openrouter_model"];
        if (j.contains("brave_key"))       brave_key             = j["brave_key"];
        // llm_render_game intentionally not persisted — renderer is game-session specific
        if (j.contains("ai_profiles") && j["ai_profiles"].is_array()) {
            g_cfg.ai_profiles.clear();
            for (auto& p : j["ai_profiles"]) {
                AiProfile ap;
                ap.name     = p.value("name",     "");
                ap.provider = p.value("provider", "ollama");
                ap.model    = p.value("model",    "");
                ap.url      = p.value("url",      "");
                if (!ap.name.empty() && !ap.model.empty())
                    g_cfg.ai_profiles.push_back(ap);
            }
        }
    } catch (...) {}
}

void save_settings() {
    json j;
    j["design_provider"]  = provider_to_str(g_cfg.design_provider);
    j["design_model"]     = g_cfg.design_model;
    j["scripts_path"]     = g_cfg.scripts_path;
    if (!g_cfg.project_title.empty()) j["project_title"] = g_cfg.project_title;
    j["sessions_path"]    = g_cfg.sessions_path;
    j["knowledge_path"]   = g_cfg.knowledge_path;
    j["ollama_model"]     = ollama_model;
    j["ollama_url"]       = ollama_baseUrl;
    j["openai_url"]       = openai_baseUrl;
    j["gemini_key"]       = gemini_key;
    j["gemini_model"]     = gemini_model;
    j["openai_key"]       = openai_api_key;
    j["openai_model"]     = openai_model;
    j["claude_key"]       = claude_api_key;
    j["claude_model"]     = claude_model;
    j["openrouter_key"]   = openrouter_api_key;
    j["openrouter_model"] = openrouter_model;
    if (!brave_key.empty()) j["brave_key"] = brave_key;
    // llm_render_game not saved — resets to false on each startup
    json profs = json::array();
    for (auto& p : g_cfg.ai_profiles)
        profs.push_back({{"name",p.name},{"provider",p.provider},{"model",p.model},{"url",p.url}});
    j["ai_profiles"] = profs;
    std::ofstream f(settings_file);
    f << j.dump(2);
}

// ─── LLM call wrapper ────────────────────────────────────────────────────────

std::string llm_call(AIProvider prov, const std::string& model,
                     const std::string& sys, const std::vector<Message>& hist,
                     const std::string& prompt, const std::string& schema = "",
                     const std::string& custom_url = "") {
    // Check required API keys
    if (prov == AIProvider::GEMINI     && gemini_key.empty())
        return "[ERROR] Gemini key missing. Use: /set gemini_key <key>";
    if (prov == AIProvider::OPENAI     && openai_api_key.empty())
        return "[ERROR] OpenAI key missing. Use: /set openai_key <key>";
    if (prov == AIProvider::CLAUDE     && claude_api_key.empty())
        return "[ERROR] Claude key missing. Use: /set claude_key <key>";
    if (prov == AIProvider::OPENROUTER && openrouter_api_key.empty())
        return "[ERROR] OpenRouter key missing. Use: /set or_key <key>";

    // Per-call endpoint resolution. Do NOT mutate the global URL strings here:
    // this function runs concurrently on the main thread and the batch sim
    // thread, so a temporary global override is a data race.
    std::string url_ollama = custom_url.empty() ? ollama_baseUrl : custom_url;
    std::string url_openai = custom_url.empty() ? openai_baseUrl : custom_url;

    dlog("llm_call", provider_to_str(prov) + "/" + model + " prompt=" + prompt.substr(0, 120));

    std::string result;
    if      (prov == AIProvider::GEMINI)     result = gemini_query    (sys, hist, prompt, schema, model);
    else if (prov == AIProvider::OPENAI)     result = openai_query    (sys, hist, prompt, schema, model, url_openai);
    else if (prov == AIProvider::CLAUDE)     result = claude_query    (sys, hist, prompt, schema, model);
    else if (prov == AIProvider::OPENROUTER) result = openrouter_query(sys, hist, prompt, schema, model);
    else                                     result = ollama_query    (sys, hist, prompt, schema, model, url_ollama);

    dlog("llm_resp", result.substr(0, 200));
    return result;
}

// ─── Script utilities ────────────────────────────────────────────────────────

std::vector<std::string> list_scripts() {
    std::vector<std::string> out;
    if (!fs::exists(g_cfg.scripts_path)) return out;
    for (const auto& e : fs::directory_iterator(g_cfg.scripts_path)) {
        if (e.path().extension() == ".lua")
            out.push_back(e.path().filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Find a script whose name (without _logic.lua / .lua) appears in the input string.
// Returns filename (e.g. "azul_logic.lua") or "" if not found.
std::string find_script_for_game(const std::string& input_lower) {
    auto scripts = list_scripts();
    for (const auto& s : scripts) {
        // derive candidate names: "azul_logic.lua" → ["azul_logic", "azul"]
        std::string stem = s;
        if (stem.size() > 4) stem = stem.substr(0, stem.size() - 4); // strip .lua
        std::vector<std::string> candidates = {stem};
        // strip common suffixes: _logic, _game, _sim
        for (auto& sfx : {"_logic", "_game", "_sim"}) {
            std::string sfx_str = sfx;
            if (stem.size() > sfx_str.size() &&
                stem.substr(stem.size() - sfx_str.size()) == sfx_str) {
                candidates.push_back(stem.substr(0, stem.size() - sfx_str.size()));
            }
        }
        // also split on digits/underscores for things like "7wd"
        for (const auto& c : candidates) {
            std::string cl = c;
            std::transform(cl.begin(), cl.end(), cl.begin(), ::tolower);
            // replace underscores with spaces for matching
            std::string cl_space = cl;
            std::replace(cl_space.begin(), cl_space.end(), '_', ' ');
            if (input_lower.find(cl) != std::string::npos ||
                (!cl_space.empty() && cl_space != cl &&
                 input_lower.find(cl_space) != std::string::npos))
                return s;
        }
    }
    return "";
}

// Extract ```lua ... ``` blocks from LLM response
std::vector<std::string> extract_lua_blocks(const std::string& text) {
    std::vector<std::string> blocks;
    std::regex re("```lua\\s*\\n([\\s\\S]*?)\\n```");
    auto begin = std::sregex_iterator(text.begin(), text.end(), re);
    for (auto it = begin; it != std::sregex_iterator(); ++it)
        blocks.push_back((*it)[1].str());
    return blocks;
}

bool save_script(const std::string& name, const std::string& code) {
    std::string path = g_cfg.scripts_path + name;
    if (path.size() < 4 || path.substr(path.size()-4) != ".lua")
        path += ".lua";
    std::ofstream f(path);
    if (!f.is_open()) return false;
    f << code;
    return true;
}

// ─── JSONL simulation logging ────────────────────────────────────────────────
// Format: one JSON object per line.
// First line: {"type":"header", "script":..., "players":[...], "num_games":...}
// Subsequent lines: per-turn records (see append_turn_to_jsonl)

void append_turn_to_jsonl(const std::string& file,
                           const std::string& p_id, const std::string& p_type,
                           const std::string& p_prov, const std::string& p_model,
                           const std::string& prompt, const std::string& response,
                           const std::string& error, bool accepted, int retry,
                           const std::vector<Message>& hist, const std::string& state) {
    json j;
    j["player_id"]       = p_id;
    j["player_type"]     = p_type;
    j["player_provider"] = p_prov;
    j["player_model"]    = p_model;
    j["prompt"]          = prompt;
    j["response"]        = response;
    j["accepted"]        = accepted;
    j["retry_num"]       = retry;
    j["error_msg"]       = error;
    j["state_after"]     = state;

    // ISO timestamp
    auto now = std::chrono::system_clock::now();
    auto t   = std::chrono::system_clock::to_time_t(now);
    std::ostringstream ts;
    ts << std::put_time(std::gmtime(&t), "%Y-%m-%dT%H:%M:%SZ");
    j["timestamp"] = ts.str();

    json jh = json::array();
    for (const auto& m : hist)
        jh.push_back({{"role", m.role}, {"content", m.content}, {"player_id", m.player_id}});
    j["chat_history"] = jh;

    std::ofstream out(file, std::ios::app);
    if (out.is_open()) out << j.dump() << "\n";
    else std::cerr << C::YLW << "[WARN] Cannot write to " << file << C::R << "\n";
}

bool load_session_from_jsonl(const std::string& file, sol::state& lua,
                              std::vector<Message>& hist) {
    std::ifstream in(file);
    if (!in.is_open()) return false;
    // Keep the last TURN record (has state_after). Substring checks are not
    // enough: header/game_end records have no state, and chat_history content
    // can contain arbitrary text.
    std::string line, last;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        try {
            auto j = json::parse(line);
            if (j.contains("state_after") && j["state_after"].is_string()
                && !j["state_after"].get<std::string>().empty())
                last = line;
        } catch (...) {}
    }
    if (last.empty()) return false;
    try {
        auto j = json::parse(last);
        sol::protected_function rs = lua["restore_state"];
        if (!rs.valid()) { std::cerr << "[ERROR] restore_state missing\n"; return false; }
        auto r = rs(j["state_after"].get<std::string>());
        if (!r.valid()) { std::cerr << "[ERROR] restore_state error\n"; return false; }
        sol::table res = r;
        if (!res["success"]) { std::cerr << "[ERROR] State restore failed\n"; return false; }
        hist.clear();
        for (const auto& m : j.value("chat_history", json::array()))
            hist.push_back({m.value("role",""), m.value("content",""), m.value("player_id","")});
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[ERROR] " << e.what() << "\n";
        return false;
    }
}

// ─── Balance statistics ──────────────────────────────────────────────────────

struct SimStats {
    std::map<std::string, int>    win_counts;
    std::map<std::string, int>    move_counts;
    std::map<std::string, int>    retry_counts;
    int total_games  = 0;
    int total_turns  = 0;
};

SimStats compute_stats(const std::string& file) {
    SimStats s;
    std::ifstream in(file);
    if (!in.is_open()) return s;

    std::map<int, std::set<std::string>> game_players; // game_idx -> player_ids seen
    int current_game = 0;

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        try {
            auto j = json::parse(line);
            std::string pid   = j.value("player_id", "?");
            bool accepted     = j.value("accepted", false);
            int  retry        = j.value("retry_num", 0);

            if (accepted) {
                s.move_counts[pid]++;
                s.total_turns++;
            }
            if (retry > 0) s.retry_counts[pid] += retry;

            // Detect game completion via game_end records
            if (j.value("type", "") == "game_end") {
                s.total_games++;
                if (j.contains("winner") && !j["winner"].is_null())
                    s.win_counts[j["winner"].get<std::string>()]++;
            }
        } catch (...) {}
    }
    return s;
}

void print_stats(const SimStats& s) {
    if (s.total_games == 0) {
        nc_out(C::YLW + "No completed games in session log.\n" + C::R);
        return;
    }
    std::ostringstream ss;
    ss << "\n" << C::B << "── Balance Statistics ──────────────────\n" << C::R;
    ss << "  Total games: " << s.total_games << "\n";
    ss << "  Total turns: " << s.total_turns << "\n\n";
    ss << "  Win rates:\n";
    for (const auto& [pid, wins] : s.win_counts) {
        double pct = 100.0 * wins / s.total_games;
        std::string bar;
        for (int b = 0; b < static_cast<int>(pct / 2); ++b) bar += "#";
        std::string flag = (pct > 55.0) ? C::RED + " ⚠ unbalanced" + C::R : C::GRN + " ✓" + C::R;
        ss << "  " << pid << ": " << wins << "/" << s.total_games
           << " (" << std::fixed << std::setprecision(1) << pct << "%) "
           << bar << flag << "\n";
    }
    ss << "\n  Retry rates (invalid moves):\n";
    for (const auto& [pid, r] : s.retry_counts) {
        int moves = s.move_counts.count(pid) ? s.move_counts.at(pid) : 1;
        ss << "  " << pid << ": " << r << " retries / " << moves << " moves ("
           << std::fixed << std::setprecision(1) << (100.0 * r / moves) << "%)\n";
    }
    ss << "\n";
    nc_out(ss.str());
}

// ─── History helpers (from bgai) ─────────────────────────────────────────────

std::vector<Message> trim_history(const std::vector<Message>& h, int max) {
    if (max < 0 || (int)h.size() <= max) return h;
    return {h.end() - max, h.end()};
}

std::vector<Message> sanitize_history(const std::vector<Message>& h,
                                       const std::string& current_pid) {
    std::vector<Message> clean;
    for (const auto& m : h) {
        if (m.role == "assistant") {
            try {
                auto j = json::parse(m.content);
                if (j.contains("action")) {
                    if (m.player_id == current_pid) { clean.push_back(m); continue; }
                    clean.push_back({"assistant",
                        json({{"action", j["action"]}}).dump(), m.player_id});
                    continue;
                }
            } catch (...) {}
        }
        clean.push_back(m);
    }
    return clean;
}

// NOTE: callers must guard against lua_prov being empty for AI players —
// the design LLM is NEVER a sim-player fallback (see AI-profiles invariant).
std::pair<AIProvider, std::string> resolve_player(const std::string& lua_prov,
                                                   const std::string& lua_model) {
    AIProvider prov = str_to_provider(lua_prov); // empty → OLLAMA default, not design provider
    std::string mdl = lua_model;
    if (mdl.empty() || mdl == "default") {
        switch (prov) {
            case AIProvider::GEMINI:     mdl = gemini_model;     break;
            case AIProvider::OPENAI:     mdl = openai_model;     break;
            case AIProvider::CLAUDE:     mdl = claude_model;     break;
            case AIProvider::OPENROUTER: mdl = openrouter_model; break;
            default:                     mdl = ollama_model;     break;
        }
    }
    return {prov, mdl};
}

// ─── Simulation loop ─────────────────────────────────────────────────────────

struct PlayerCfg {
    std::string id;
    AIProvider  provider  = AIProvider::OLLAMA;
    std::string model;
    std::string url;
    bool        is_human  = false;
};

struct SimConfig {
    std::string         script;
    int                 num_games  = 1;
    std::vector<PlayerCfg> players;
    int                 lookahead  = 0;
    std::string         resume_from;   // if set: restore mid-game state from this JSONL
};

// Deferred sim: orchestrator_execute sets this; REPL runs it after tool loop returns
// (avoids calling lua.script_file() deep inside the tool loop's C stack)
static std::optional<SimConfig> g_pending_sim;

// Deferred interview: set by orchestrator start_interview tool; REPL runs it after tool loop
static std::optional<std::string> g_pending_interview; // topic string

// ─── Guided design pipeline (/design, @design) ───────────────────────────────
// concept → mechanics → prototype → simulate → analyze → rulebook.
// Phase state persists across REPL turns so the user can pause/resume.
struct DesignFlow {
    bool        active    = false;
    bool        completed = false; // a full pipeline finished; gdd retained for /rules etc.
    int         phase     = 0;     // index into DESIGN_PHASES
    std::string gdd;               // accumulated game design document
};
static DesignFlow g_design_flow;
static bool g_pending_design = false; // set by start_design_pipeline tool; REPL runs after tool loop
static const char* DESIGN_PHASES[] = {"concept", "mechanics", "prototype", "simulate", "analyze", "rulebook"};
static const int   DESIGN_NPHASES  = 6;

void write_session_header(const std::string& file, const SimConfig& cfg) {
    json j;
    j["type"]      = "header";
    j["script"]    = cfg.script;
    j["num_games"] = cfg.num_games;
    json jp = json::array();
    for (const auto& p : cfg.players)
        jp.push_back({{"id",p.id},{"provider",provider_to_str(p.provider)},
                      {"model",p.model},{"url",p.url},{"is_human",p.is_human}});
    j["players"] = jp;
    auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::ostringstream ts;
    ts << std::put_time(std::gmtime(&t), "%Y-%m-%dT%H:%M:%SZ");
    j["started_at"] = ts.str();
    std::ofstream out(file, std::ios::app);
    if (out.is_open()) out << j.dump() << "\n";
}

struct SessionHeader {
    std::string            script;
    int                    num_games = 1;
    std::vector<PlayerCfg> players;
    bool valid = false;
};

SessionHeader read_session_header(const std::string& file) {
    SessionHeader h;
    std::ifstream in(file);
    if (!in.is_open()) return h;
    std::string line;
    if (!std::getline(in, line) || line.empty()) return h;
    try {
        auto j = json::parse(line);
        if (j.value("type","") != "header") return h;
        h.script    = j.value("script","");
        h.num_games = j.value("num_games", 1);
        for (const auto& p : j.value("players", json::array())) {
            PlayerCfg pc;
            pc.id       = p.value("id","");
            pc.provider = str_to_provider(p.value("provider","ollama"));
            pc.model    = p.value("model","");
            pc.url      = p.value("url","");
            pc.is_human = p.value("is_human", false);
            h.players.push_back(pc);
        }
        h.valid = !h.script.empty();
    } catch (...) {}
    return h;
}

// ─── AI Profile helpers ──────────────────────────────────────────────────────

static std::vector<const AiProfile*> find_profiles(const std::string& name_in) {
    std::string q = name_in;
    std::transform(q.begin(), q.end(), q.begin(), ::tolower);
    std::vector<const AiProfile*> exact, prefix;
    for (auto& p : g_cfg.ai_profiles) {
        std::string pn = p.name;
        std::transform(pn.begin(), pn.end(), pn.begin(), ::tolower);
        if (pn == q)                  exact.push_back(&p);
        else if (pn.rfind(q, 0) == 0) prefix.push_back(&p);
    }
    return exact.empty() ? prefix : exact;
}

// Resolve profile name → PlayerCfg fields. Returns error string on failure.
static std::string resolve_profile_to_player(const std::string& profile_name,
                                              PlayerCfg& out) {
    auto hits = find_profiles(profile_name);
    if (hits.empty())
        return "Unknown AI profile '" + profile_name
               + "'. Add with /profile add <name> <provider> <model> "
               + "or ask the assistant.";
    if (hits.size() > 1) {
        std::string names;
        for (auto* h : hits) names += " " + h->name;
        return "Ambiguous profile '" + profile_name + "': matches" + names
               + ". Be more specific.";
    }
    auto* p   = hits[0];
    out.provider = str_to_provider(p->provider);
    out.model    = p->model;
    out.url      = p->url;
    return "";
}

// ─────────────────────────────────────────────────────────────────────────────

// Forward declarations (defined later, after game session helpers)
static std::string game_load_script(const std::string& script_name);
static void        game_show_display();

void run_simulation(SimConfig cfg) {
    std::string script_path = g_cfg.scripts_path + cfg.script;
    if (!fs::exists(script_path)) {
        std::cerr << C::RED << "[ERROR] Script not found: " << script_path << C::R << "\n";
        return;
    }
    if (cfg.players.empty()) {
        nc_err("[ERROR] No players configured. Use /sim p1:<profile> p2:<profile> "
               "(see /profiles) or launch_sim with a players array.\n");
        return;
    }

    bool has_human = std::any_of(cfg.players.begin(), cfg.players.end(),
                                  [](const PlayerCfg& p){ return p.is_human; });

    // ── Interactive mode: 1 game (human or single-game design session) ─────
    // Load into g_game instead of running a blocking loop.
    if (has_human || cfg.num_games == 1) {
        if (has_human && cfg.num_games > 1) cfg.num_games = 1;

        std::string err = game_load_script(cfg.script);
        if (!err.empty()) {
            std::cerr << C::RED << "[ERROR] " << err << C::R << "\n";
            return;
        }

        // Store player slots in g_game
        for (auto& pc : cfg.players) {
            GameSession::PlayerSlot slot;
            slot.id          = pc.id;
            slot.provider_str = provider_to_str(pc.provider);
            slot.model       = pc.model;
            slot.url         = pc.url;
            slot.is_human    = pc.is_human;
            g_game.players.push_back(slot);
        }

        // Generate initial state — or restore from a previous session (/resume)
        int np = (int)cfg.players.size();
        bool restored = false;
        if (!cfg.resume_from.empty()) {
            std::vector<Message> restored_hist;
            if (load_session_from_jsonl(cfg.resume_from, g_game.lua, restored_hist)) {
                for (auto& m : restored_hist)
                    g_game.hist.push_back({m.role, m.content, m.player_id});
                restored = true;
                nc_out(C::GRN + "  State restored from " + cfg.resume_from + "\n" + C::R);
            } else {
                nc_err("[WARN] State restore failed (" + cfg.resume_from + ") — starting fresh.\n");
            }
        }
        if (!restored) {
            try {
                if (g_game.compat_mode) g_game.lua["generate_initial_state"]();
                else                    g_game.lua["generate_initial_state"](np);
            } catch (const std::exception& e) {
                std::cerr << C::RED << "[LUA] generate_initial_state: " << e.what() << C::R << "\n";
                return;
            }
        }

        // Build Lua player ID mapping AND patch GameState.players types from C++ config.
        // Scripts like azul hardcode player types in generate_initial_state — override them here.
        try {
            sol::optional<sol::table> gs = g_game.lua["GameState"];
            if (gs) {
                sol::optional<sol::table> lp = (*gs)["players"];
                if (lp) for (int i = 1; i <= np; ++i) {
                    sol::optional<sol::table> p = (*lp)[i];
                    if (p) {
                        g_game.lua_player_ids.push_back((*p).get_or<std::string>("id",""));
                        // Patch type/provider/model from MeepleMind config
                        if (i - 1 < (int)cfg.players.size()) {
                            const PlayerCfg& pc = cfg.players[i - 1];
                            (*p)["type"] = pc.is_human ? "HUMAN" : "AI";
                            if (!pc.is_human) {
                                (*p)["provider"] = provider_to_str(pc.provider);
                                if (!pc.model.empty()) (*p)["model"] = pc.model;
                                if (!pc.url.empty())   (*p)["url"]   = pc.url;
                            }
                        }
                    }
                }
            }
        } catch (...) {}

        // Create session log file
        auto now  = std::chrono::system_clock::now();
        auto t    = std::chrono::system_clock::to_time_t(now);
        std::ostringstream ts;
        ts << std::put_time(std::localtime(&t), "%Y%m%d_%H%M%S");
        std::string base = cfg.script.substr(0, cfg.script.size()-4);
        g_game.session_file = g_cfg.sessions_path + base + "_" + ts.str() + ".jsonl";
        g_last_session_file = g_game.session_file;
        write_session_header(g_game.session_file, cfg);

        say(Agent::SIM_DIRECTOR,
            "Game loaded: " + cfg.script + "\n"
            "Players: " + std::to_string(np) + " | "
            "Log: " + g_game.session_file + "\n"
            "Switch to the game panel (TAB or click) to play.");

        // Update game panel title
        g_web.set_title(cfg.script);
        g_web.game_doc_mode = false;
        g_web.game_visible = true;
        game_show_display();
        return;
    }

    // ── Batch mode: AI-only, N>1 games → background thread ────────────────
    if (g_sim.is_running()) {
        say(Agent::SIM_DIRECTOR, "A simulation is already running. Use sim_status to check progress.");
        return;
    }

    // Build session filename
    auto now   = std::chrono::system_clock::now();
    auto t     = std::chrono::system_clock::to_time_t(now);
    std::ostringstream ts;
    ts << std::put_time(std::localtime(&t), "%Y%m%d_%H%M%S");
    std::string base = cfg.script.substr(0, cfg.script.size() - 4); // strip .lua
    std::string session_file = g_cfg.sessions_path + base + "_" + ts.str() + ".jsonl";

    write_session_header(session_file, cfg);

    // Set sim runner metadata (main-thread readable via sim_status tool)
    g_sim.session_file  = session_file;
    g_last_session_file = session_file;
    g_sim.script        = cfg.script;
    g_sim.games_total  = cfg.num_games;
    g_sim.games_done   = 0;
    g_sim.cancel       = false;
    g_sim.running      = true;

    say(Agent::SIM_DIRECTOR,
        "Batch sim started in background.\n"
        "Script: " + cfg.script + "\n"
        "Games:  " + std::to_string(cfg.num_games) + "\n"
        "Log:    " + session_file + "\n"
        "Use sim_status to check progress.");

    // Launch in background thread — owns its own sol::state, never touches g_game.
    // Capture by value: cfg, session_file, script_path are all self-contained.
    std::string scripts_path = g_cfg.scripts_path;
    std::string sessions_path = g_cfg.sessions_path;
    int max_hist = g_cfg.max_history_turns;

    if (g_sim.thread.joinable()) g_sim.thread.detach();
    g_sim.thread = std::thread([cfg, session_file, script_path,
                                scripts_path, sessions_path, max_hist]() mutable {

    // INVARIANT: g_sim.running must be cleared on EVERY exit path of this
    // thread (early returns included), or all future sims are blocked.
    struct RunGuard { ~RunGuard() { g_sim.running = false; } } run_guard;

    int win_count_total = 0;
    std::map<std::string, int> wins;
    auto sim_start = std::chrono::steady_clock::now();

    auto sim_elapsed_str = [&]() -> std::string {
        auto s = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - sim_start).count();
        char buf[16]; snprintf(buf, sizeof(buf), "%02lld:%02lld", (long long)(s/60), (long long)(s%60));
        return buf;
    };
    auto sim_title = [&](int game, int turn) {
        std::string t = "[SIM] Game " + std::to_string(game) + "/" + std::to_string(cfg.num_games);
        if (turn > 0) t += " | Turn " + std::to_string(turn);
        t += " | " + sim_elapsed_str();
        g_web.set_title(t);
    };

    if (g_web_mode) {
        g_web.game_doc_mode = false;
        g_web.game_visible = true;
        g_web.set_title("[SIM] Game 0/" + std::to_string(cfg.num_games) + " — starting...");
        std::string header = "Batch sim: " + std::to_string(cfg.num_games) + " games";
        for (auto& p : cfg.players)
            header += " | " + p.id + ":" + (p.is_human ? "human" : provider_to_str(p.provider) + "/" + p.model);
        g_web.push_game_log(header + "\n");
    }

    int consecutive_aborts = 0;

    // Sim cancellation uses g_sim.cancel (NOT g_cancel_requested — that flag is
    // for the design LLM and is reset by the REPL on every user input).
    auto sim_cancelled = []{ return g_sim.cancel.load() || !g_web.running.load(); };

    for (int game = 1; game <= cfg.num_games; ++game) {
        if (sim_cancelled()) {
            std::string msg = "[SIM] Cancelled after " + std::to_string(game-1) + " games.";
            nc_out(C::YLW + msg + C::R + "\n");
            if (g_web_mode) g_web.push_chat(msg, false, "SIM");
            break;
        }
        sol::state lua;
        lua.open_libraries(sol::lib::base, sol::lib::package,
                           sol::lib::string, sol::lib::table,
                           sol::lib::math,   sol::lib::os,
                           sol::lib::io);

        try {
            lua["package"]["path"] = make_lua_lib_path(scripts_path) + lua["package"]["path"].get<std::string>();
        } catch (...) {
            lua["package"]["path"] = make_lua_lib_path(scripts_path);
        }

        lua.set_function("print", [](sol::variadic_args va) {
            std::string line;
            for (auto v : va) {
                if (v.is<std::string>())     line += v.as<std::string>() + " ";
                else if (v.is<int>())        line += std::to_string(v.as<int>()) + " ";
                else if (v.is<double>())     line += std::to_string(v.as<double>()) + " ";
            }
            nc_out(line + "\n");
        });

        lua.set_exception_handler([](lua_State* L, sol::optional<const std::exception&> ex,
                                     sol::string_view desc) -> int {
            nc_err(C::RED + "[LUA] " + std::string(desc) + C::R + "\n");
            if (ex) nc_err("  " + std::string(ex->what()) + "\n");
            return sol::stack::push(L, desc);
        });

        try { lua.script_file(script_path); }
        catch (const std::exception& e) {
            nc_err(C::RED + "[ERROR] Script load: " + e.what() + C::R + "\n");
            return;
        }

        // Detect bgai-style script (missing new-interface functions)
        bool compat_mode = !lua["get_json_schema"].valid()
                        || !lua["get_user_prompt"].valid();
        if (compat_mode)
            nc_out(C::GRY + "  [compat] bgai-style script detected\n" + C::R);

        // Init — restore from save, or start fresh
        std::string sys;
        try { sys = lua["get_system_prompt"]().get<std::string>(); } catch (...) {}
        std::vector<Message> hist;
        bool game_over = false;

        int np = (int)cfg.players.size();
        if (!cfg.resume_from.empty() && game == 1) {
            nc_out(C::GRY + "  Restoring state from " + cfg.resume_from + "...\n" + C::R);
            if (!load_session_from_jsonl(cfg.resume_from, lua, hist)) {
                nc_err(C::RED + "[ERROR] State restore failed — starting fresh.\n" + C::R);
                try {
                    if (compat_mode) lua["generate_initial_state"]();
                    else             lua["generate_initial_state"](np);
                } catch (const std::exception& e) {
                    nc_err(C::RED + "[LUA] generate_initial_state: " + e.what() + C::R + "\n");
                    return;
                }
            } else {
                nc_out(C::GRN + "  State restored. Continuing from last saved turn.\n" + C::R);
            }
        } else {
            try {
                if (compat_mode) lua["generate_initial_state"]();
                else             lua["generate_initial_state"](np);
            } catch (const std::exception& e) {
                nc_err(C::RED + "[LUA] generate_initial_state: " + e.what() + C::R + "\n");
                return;
            }
        }

        if (g_web_mode) {
            g_web.push_game_log("\n── Game " + std::to_string(game) + "/" + std::to_string(cfg.num_games) + " ──\n");
            sim_title(game, 0);
        }

        // Build position-based Lua→SimConfig player mapping.
        // Scripts often use different IDs ("Player 1") than SimConfig ("p1").
        // Map by index: Lua players[1] → cfg.players[0], etc.
        std::vector<std::string> lua_player_ids;
        try {
            sol::optional<sol::table> gs = lua["GameState"];
            if (gs) {
                sol::optional<sol::table> lp = (*gs)["players"];
                if (lp) {
                    for (int i = 1; i <= np; ++i) {
                        sol::optional<sol::table> p = (*lp)[i];
                        if (p) lua_player_ids.push_back((*p).get_or<std::string>("id", ""));
                    }
                }
            }
        } catch (...) {}

        int  turn_num  = 0;
        bool game_aborted = false;
        std::string abort_reason;

        while (!game_over) {
            if (sim_cancelled()) { game_over = true; break; }
            std::string pid, ptype, lprov, lmdl, lurl;
            try {
                sol::protected_function gap = lua["get_active_player"];
                if (!gap.valid()) { game_over = true; break; }
                auto res = gap();
                if (!res.valid()) { game_over = true; break; }
                sol::table active = res;
                pid   = active.get_or<std::string>("id",       "");
                ptype = active.get_or<std::string>("type",     "AI");
                lprov = active.get_or<std::string>("provider", "");
                lmdl  = active.get_or<std::string>("model",    "");
                lurl  = active.get_or<std::string>("url",      "");
            } catch (const std::exception& e) {
                nc_err(C::RED + "[LUA] get_active_player: " + e.what() + C::R + "\n");
                game_over = true; break;
            }

            // Override with SimConfig by direct ID match, then by position mapping,
            // then by numeric suffix ("p1"→"1") for scripts using numeric IDs.
            for (size_t i = 0; i < cfg.players.size(); ++i) {
                bool match = (cfg.players[i].id == pid);
                if (!match && i < lua_player_ids.size() && lua_player_ids[i] == pid)
                    match = true;
                if (!match) {
                    const std::string& sid = cfg.players[i].id;
                    auto np = sid.find_first_of("0123456789");
                    if (np != std::string::npos && sid.substr(np) == pid) match = true;
                }
                if (match) {
                    const auto& pc = cfg.players[i];
                    if (pc.is_human)       ptype = "HUMAN";
                    else                   lprov = provider_to_str(pc.provider);
                    if (!pc.model.empty()) lmdl  = pc.model;
                    if (!pc.url.empty())   lurl  = pc.url;
                    break;
                }
            }

            if (ptype == "AI" && lprov.empty()) {
                // No profile/slot matched and the script supplies no provider.
                // The design LLM must never silently become a player.
                abort_reason = "no AI config for player '" + pid
                             + "' (player id mismatch between script and sim config)";
                game_aborted = true;
                game_over    = true;
                nc_err(C::YLW + "⚠ [SIM game " + std::to_string(game) + "] " + abort_reason + C::R + "\n");
                if (g_web_mode) g_web.push_chat("⚠ [SIM] " + abort_reason, true, "SIM");
                break;
            }

            auto [prov, mdl] = resolve_player(lprov, lmdl);
            turn_num++;

            if (ptype == "AI") {

            // Update board zone (TUI: static top panel; non-TUI: prints inline)
            try {
                sol::protected_function df = lua["get_display_state"];
                if (df.valid()) {
                    auto dr = df();
                    if (dr.valid()) TUI::update_board(dr.get<std::string>());
                }
            } catch (...) {}

            std::string state_json;
            try { state_json = lua["get_status_for_ai"]().get<std::string>(); } catch (...) {}
            // compat: old scripts don't have get_user_prompt
            std::string user_prompt;
            try {
                if (!compat_mode)
                    user_prompt = lua["get_user_prompt"](pid, state_json).get<std::string>();
                else
                    user_prompt = "Current State:\n" + state_json + "\nMake your move.";
            } catch (...) {
                user_prompt = "Current State:\n" + state_json + "\nMake your move.";
            }

            // Lookahead. Wrapped: a Lua error here would otherwise throw out of
            // the thread lambda uncaught → std::terminate.
            if (cfg.lookahead > 0) {
                std::string orig;
                try {
                    orig = lua["get_state_snapshot"]().get<std::string>();
                    for (int d = 0; d < cfg.lookahead; ++d) {
                        sol::table sp = lua["get_active_player"]();
                        std::string sp_id = sp["id"];
                        std::string sim_state = lua["get_status_for_ai"]();
                        std::string sim_prompt = "State:\n" + sim_state + "\nMake a hypothetical move.";
                        auto ch = sanitize_history(hist, sp_id);
                        auto th = trim_history(ch, 10);
                        std::string schema;
                        if (!compat_mode)                                        schema = lua["get_json_schema"]();
                        else if (lua["get_json_schema_ollama"].valid())          schema = lua["get_json_schema_ollama"]();
                        std::string sim_reply = llm_call(prov, mdl, sys, th, sim_prompt, schema, lurl);
                        sol::table r = lua["process_ai_move"](sim_reply);
                        if (!r["success"] || r["end_game"].get_or(false)) break;
                    }
                    std::string future = lua["get_status_for_ai"]();
                    lua["restore_state"](orig);
                    user_prompt += "\n\nSimulation (" + std::to_string(cfg.lookahead)
                                + " turns ahead):\n" + future + "\nMake your real move.";
                } catch (const std::exception& e) {
                    nc_err(C::RED + "[LUA] lookahead failed: " + std::string(e.what()) + C::R + "\n");
                    if (!orig.empty()) { try { lua["restore_state"](orig); } catch (...) {} }
                }
            }

            // compat: old scripts use get_json_schema_ollama / get_json_schema_gemini
            std::string schema;
            try {
                if (!compat_mode) {
                    schema = lua["get_json_schema"]().get<std::string>();
                } else if (prov == AIProvider::GEMINI && lua["get_json_schema_gemini"].valid()) {
                    schema = lua["get_json_schema_gemini"]().get<std::string>();
                } else if (lua["get_json_schema_ollama"].valid()) {
                    schema = lua["get_json_schema_ollama"]().get<std::string>();
                }
            } catch (...) {}

            bool accepted = false;
            std::string reply, err;
            int retry = 0;

            while (!accepted && retry < 3) {
                if (sim_cancelled()) { retry = 99; break; }
                auto ch = sanitize_history(hist, pid);
                auto th = trim_history(ch, max_hist);
                reply = llm_call(prov, mdl, sys, th, user_prompt, schema, lurl);

                try {
                    sol::protected_function pam = lua["process_ai_move"];
                    auto pr = pam(reply);
                    if (pr.valid()) {
                        sol::table r = pr;
                        if (r["success"].get_or(false)) {
                            accepted  = true;
                            game_over = r["end_game"].get_or(false);
                        } else {
                            err = r["error"].get_or(std::string("unknown error"));
                            retry++;
                            user_prompt = "State:\n" + state_json + "\nERROR: " + err + "\nTry again.";
                        }
                    } else {
                        sol::error se = pr;
                        err = se.what();
                        retry++;
                        user_prompt = "State:\n" + state_json + "\nERROR: " + err + "\nTry again.";
                    }
                } catch (const std::exception& e) {
                    err = e.what();
                    retry++;
                    user_prompt = "State:\n" + state_json + "\nERROR: " + err + "\nTry again.";
                }

                std::string snap;
                try { snap = lua["get_state_snapshot"]().get<std::string>(); } catch (...) {}
                append_turn_to_jsonl(session_file, pid, ptype, lprov, mdl,
                                     user_prompt, reply, err, accepted, retry, hist, snap);
                hist.push_back({"assistant", reply, pid});

                if (accepted && g_web_mode) {
                    // Update board
                    try {
                        sol::protected_function df = lua["get_display_state"];
                        if (df.valid()) {
                            auto dr = df();
                            if (dr.valid()) g_web.set_board(dr.get<std::string>());
                        }
                    } catch (...) {}
                    // Move summary in game log
                    std::string move_str = pid + ": ";
                    try {
                        auto rj = json::parse(reply);
                        int cnt = 0;
                        for (auto& [k, v] : rj.items()) {
                            if (cnt++) move_str += ", ";
                            move_str += k + "=" + v.dump();
                            if (cnt >= 5) { move_str += "..."; break; }
                        }
                    } catch (...) {
                        move_str += reply.substr(0, 120);
                    }
                    g_web.push_game_log(move_str + "\n");
                    sim_title(game, turn_num);
                }
            }

            if (!accepted) {
                abort_reason = pid + " failed 3 moves — " + err;
                game_aborted = true;
                game_over = true;
                std::string amsg = "⚠ [SIM game " + std::to_string(game) + "] " + abort_reason;
                nc_err(C::YLW + amsg + C::R + "\n");
                if (g_web_mode) {
                    g_web.push_game_log(amsg + "\n");
                    g_web.push_chat(amsg, true, "SIM");
                }
                dlog("SIM", "abort: " + abort_reason);
            }

            } else if (ptype == "HUMAN") {

            // ── HUMAN TURN ──────────────────────────────────────────────────
            std::cout << "\n" << C::B << C::WHT
                      << "══════════════════════════════════\n"
                      << " YOUR TURN  [" << pid << "]\n"
                      << "══════════════════════════════════\n" << C::R;

            // Show board (TUI: updates static board zone; non-TUI: prints inline)
            try {
                sol::protected_function df = lua["get_display_state"];
                if (df.valid()) {
                    auto dr = df();
                    if (dr.valid()) TUI::update_board(dr.get<std::string>());
                }
            } catch (...) {}

            // Get instructions from script if available
            std::string instructions = "Enter your move";
            try {
                sol::protected_function hpi = lua["get_human_prompt_instructions"];
                if (hpi.valid()) {
                    auto r = hpi();
                    if (r.valid()) instructions = r.get<std::string>();
                }
            } catch (...) {}

            bool accepted_human = false;
            while (!accepted_human) {
                std::string saved_snap;
                try { saved_snap = lua["get_state_snapshot"](); } catch (...) {}

#ifdef HAVE_READLINE
                char* ln = readline((instructions + "\n> ").c_str());
                std::string human_move = ln ? ln : "";
                if (ln && !human_move.empty()) add_history(ln);
                free(ln);
#else
                std::cout << instructions << "\n> ";
                std::string human_move;
                std::getline(std::cin, human_move);
#endif
                if (human_move.empty()) continue;

                bool move_ok = false;
                bool move_end_game = false;
                std::string move_err;
                try {
                    sol::protected_function phm = lua["process_human_move"];
                    auto pr = phm(human_move);
                    if (pr.valid()) {
                        sol::table r = pr;
                        move_ok = r["success"].get_or(false);
                        move_end_game = r["end_game"].get_or(false);
                        if (!move_ok) move_err = r["error"].get_or(std::string("unknown error"));
                    } else {
                        sol::error se = pr;
                        move_err = se.what();
                    }
                } catch (const std::exception& e) {
                    move_err = e.what();
                }
                if (!move_ok) {
                    std::cerr << C::RED << "  Invalid: " << move_err << C::R << "\n";
                    try { lua["restore_state"](saved_snap); } catch (...) {}
                    continue;
                }

                // Show board after move
                try {
                    sol::protected_function df = lua["get_display_state"];
                    if (df.valid()) {
                        auto dr = df();
                        if (dr.valid()) TUI::update_board(dr.get<std::string>());
                    }
                } catch (...) {}

                std::cout << C::GRY << "Confirm? [y/n, default y]: " << C::R;
                std::string confirm;
                std::getline(std::cin, confirm);

                if (confirm.empty() || confirm == "y" || confirm == "Y") {
                    accepted_human = true;
                    game_over = move_end_game;
                    std::string snap;
                    try { snap = lua["get_state_snapshot"]().get<std::string>(); } catch (...) {}
                    append_turn_to_jsonl(session_file, pid, "HUMAN", "human", "human",
                                         instructions, human_move, "", true, 0, hist, snap);
                    hist.push_back({"system", "Human " + pid + " played: " + human_move, pid});
                } else {
                    try { lua["restore_state"](saved_snap); } catch (...) {}
                    std::cout << C::GRY << "  Move cancelled.\n" << C::R;
                }
            }

            } else {
                std::cerr << C::RED << "  Unknown player type: " << ptype << C::R << "\n";
                game_over = true;
            } // end ptype branch

            // Also check Lua-side is_game_over() after every turn
            if (!game_over) {
                try {
                    sol::protected_function igo = lua["is_game_over"];
                    if (igo.valid()) {
                        auto r = igo();
                        if (r.valid()) game_over = r.get<bool>();
                    }
                } catch (...) {}
            }

        }

        // Determine winner — compat: old scripts may not have get_winner()
        std::string winner;
        try {
            if (lua["get_winner"].valid())
                winner = lua["get_winner"]().get<std::string>();
        } catch (...) {}
        if (!winner.empty()) wins[winner]++;
        win_count_total++;

        // Write game-end record FIRST so compute_stats sees every finished game,
        // including the one that triggers the consecutive-abort early stop below.
        {
            json ge;
            ge["type"]   = "game_end";
            ge["game"]   = game;
            ge["winner"] = winner.empty() ? json(nullptr) : json(winner);
            ge["turns"]  = turn_num;
            std::ofstream gef(session_file, std::ios::app);
            if (gef.is_open()) gef << ge.dump() << "\n";
        }

        // Early exit if script is broken (too many consecutive aborted games)
        if (game_aborted && turn_num <= 3) {
            consecutive_aborts++;
            if (consecutive_aborts >= 3) {
                std::string emsg = "[SIM] Stopped early: " + std::to_string(consecutive_aborts)
                    + " consecutive games aborted within 3 turns. Last error: " + abort_reason
                    + "\nCheck script (get_status_for_ai, get_user_prompt, process_ai_move).";
                nc_err(C::YLW + emsg + C::R + "\n");
                if (g_web_mode) g_web.push_chat(emsg, true, "SIM");
                g_sim.games_done++;
                break;
            }
        } else if (!game_aborted) {
            consecutive_aborts = 0;
        }

        // Progress (terminal only — web panel already shows title + game log)
        if (!g_web_mode) {
            std::string prog = "  Game " + std::to_string(game) + "/" + std::to_string(cfg.num_games);
            if (!winner.empty()) prog += "  winner: " + winner;
            for (const auto& [wid, w] : wins) prog += "  " + wid + ":" + std::to_string(w);
            nc_out(C::GRY + prog + C::R + "\n");
        }

        if (g_web_mode) {
            std::string result = "Result: " + (winner.empty() ? std::string("draw") : winner + " wins");
            for (const auto& [wid, w] : wins)
                result += " | " + wid + ": " + std::to_string(w) + "/" + std::to_string(game);
            result += " | " + sim_elapsed_str();
            g_web.push_game_log(result + "\n");
        }

        g_sim.games_done++;
    }

    SimStats stats = compute_stats(session_file);
    print_stats(stats);

    g_sim.running = false;

    // Summary in chat panel
    if (g_web_mode) {
        auto total_s = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - sim_start).count();
        std::ostringstream sum;
        sum << "[SIM] " << cfg.num_games << " games complete in "
            << total_s/60 << "m" << total_s%60 << "s\n";
        for (auto& [wid, w] : wins) {
            double pct = 100.0 * w / std::max(1, (int)cfg.num_games);
            sum << "  " << wid << ": " << w << " wins ("
                << std::fixed << std::setprecision(1) << pct << "%)\n";
        }
        sum << "  Log: " + session_file + "\n";
        sum << "  → /analyze to get BALANCE + PLAYTESTER report";
        g_web.push_chat(sum.str(), false, "SIM");
    }

    if (!g_web_mode)
        nc_out(C::GRN + "[SIM] Batch complete → " + session_file + C::R + "\n"
               + C::GRY + "  Analyze: /analyze " + session_file + C::R + "\n");
    }); // end batch thread lambda
}

// ─── Game session helpers ────────────────────────────────────────────────────

// Initialize a sol::state for game use (opens libs, sets lib path, overrides print).
static void init_game_lua(sol::state& lua, const std::string& lib_path) {
    lua.open_libraries(sol::lib::base, sol::lib::package,
                       sol::lib::string, sol::lib::table,
                       sol::lib::math,   sol::lib::os,
                       sol::lib::io);
    try {
        lua["package"]["path"] = lib_path +
                                 lua["package"]["path"].get<std::string>();
    } catch (...) {
        lua["package"]["path"] = lib_path;
    }
    lua.set_function("print", [](sol::variadic_args va) {
        for (auto v : va) {
            if (v.is<std::string>())  std::cout << v.as<std::string>() << " ";
            else if (v.is<int>())     std::cout << v.as<int>()         << " ";
            else if (v.is<double>())  std::cout << v.as<double>()      << " ";
        }
        std::cout << "\n";
    });
    lua.set_exception_handler([](lua_State* L, sol::optional<const std::exception&> ex,
                                 sol::string_view desc) -> int {
        std::cerr << "\033[0;31m[LUA] " << desc << "\033[0m\n";
        if (ex) std::cerr << "  " << ex->what() << "\n";
        return sol::stack::push(L, desc);
    });
}

// Load a game script into g_game. Returns error string on failure, empty on success.
static std::string game_load_script(const std::string& script_name) {
    std::string script_path = g_cfg.scripts_path + script_name;
    if (!fs::exists(script_path))
        return "Script not found: " + script_path;

    g_game.reset();
    if (g_web_mode) g_web.clear_board_renderer(); // new game = regenerate renderer if /display is on

    init_game_lua(g_game.lua, make_lua_lib_path());

    try { g_game.lua.script_file(script_path); }
    catch (const std::exception& e) {
        return std::string("Script load error: ") + e.what();
    }

    g_game.script_name  = script_name;
    g_game.compat_mode  = !g_game.lua["get_json_schema"].valid()
                       || !g_game.lua["get_user_prompt"].valid();
    try { g_game.sys_prompt = g_game.lua["get_system_prompt"]().get<std::string>(); }
    catch (...) {}

    g_game.active = true;
    return "";
}

// Advance g_game by one AI turn using g_game.players for LLM config.
// Returns a description of what happened.
static std::string game_advance_turn_direct() {
    if (!g_game.active || g_game.game_over)
        return "No active game or game already over.";

    std::string pid, ptype, lprov, lmdl, lurl;
    try {
        sol::protected_function gap = g_game.lua["get_active_player"];
        if (!gap.valid()) return "get_active_player not implemented in this script.";
        auto res = gap();
        if (!res.valid()) { g_game.game_over = true; return "get_active_player failed."; }
        sol::table active = res;
        pid   = active.get_or<std::string>("id",       "");
        ptype = active.get_or<std::string>("type",     "AI");
        lprov = active.get_or<std::string>("provider", "");
        lmdl  = active.get_or<std::string>("model",    "");
        lurl  = active.get_or<std::string>("url",      "");
    } catch (const std::exception& e) {
        return std::string("get_active_player error: ") + e.what();
    }

    // Override from stored player slots — direct ID, then lua_player_ids,
    // then numeric suffix fallback ("p1"→"1") for scripts using numeric IDs.
    for (size_t i = 0; i < g_game.players.size(); ++i) {
        bool match = (g_game.players[i].id == pid);
        if (!match && i < g_game.lua_player_ids.size()
                   && g_game.lua_player_ids[i] == pid) match = true;
        if (!match) {
            const std::string& sid = g_game.players[i].id;
            auto np = sid.find_first_of("0123456789");
            if (np != std::string::npos && sid.substr(np) == pid) match = true;
        }
        if (match) {
            const auto& pc = g_game.players[i];
            if (pc.is_human)         ptype = "HUMAN";
            else                     lprov = pc.provider_str;
            if (!pc.model.empty())   lmdl  = pc.model;
            if (!pc.url.empty())     lurl  = pc.url;
            break;
        }
    }

    if (ptype != "HUMAN" && lprov.empty())
        return "No AI config for player '" + pid + "' — the game was loaded without "
               "player profiles. Launch it via launch_sim (or /sim) to assign AI profiles; "
               "the design LLM is never used as a player.";

    auto [prov, mdl] = resolve_player(lprov, lmdl);
    g_game.turn_num++;

    if (ptype == "HUMAN")
        return "It's " + pid + "'s turn (HUMAN). Use game_display to see the board, "
               "then call eval_lua to apply the move via process_human_move(input).";

    // AI turn
    std::string state_json;
    try { state_json = g_game.lua["get_status_for_ai"]().get<std::string>(); } catch (...) {}
    std::string user_prompt;
    try {
        if (!g_game.compat_mode)
            user_prompt = g_game.lua["get_user_prompt"](pid, state_json).get<std::string>();
        else
            user_prompt = "Current State:\n" + state_json + "\nMake your move.";
    } catch (...) {
        user_prompt = "Current State:\n" + state_json + "\nMake your move.";
    }

    std::string schema;
    try {
        if (!g_game.compat_mode) schema = g_game.lua["get_json_schema"]().get<std::string>();
        else if (g_game.lua["get_json_schema_ollama"].valid())
            schema = g_game.lua["get_json_schema_ollama"]().get<std::string>();
    } catch (...) {}

    // Convert g_game.hist (GMessage) to Message for llm_call
    std::vector<Message> msg_hist;
    for (auto& m : g_game.hist)
        msg_hist.push_back({m.role, m.content, m.player_id});

    bool accepted = false;
    std::string reply, err;
    int retry = 0;
    while (!accepted && retry < 3) {
        auto ch = sanitize_history(msg_hist, pid);
        auto th = trim_history(ch, g_cfg.max_history_turns);
        reply = llm_call(prov, mdl, g_game.sys_prompt, th, user_prompt, schema, lurl);
        try {
            sol::protected_function pam = g_game.lua["process_ai_move"];
            auto pr = pam(reply);
            if (pr.valid()) {
                sol::table r = pr;
                if (r["success"].get_or(false)) {
                    accepted = true;
                    g_game.game_over = r["end_game"].get_or(false);
                } else {
                    err = r["error"].get_or(std::string("unknown"));
                    retry++;
                    user_prompt = "State:\n" + state_json + "\nERROR: " + err + "\nTry again.";
                }
            } else { sol::error se = pr; err = se.what(); retry++; }
        } catch (const std::exception& e) { err = e.what(); retry++; }

        if (!g_game.session_file.empty()) {
            std::string snap = g_game.snapshot();
            append_turn_to_jsonl(g_game.session_file, pid, ptype, lprov, mdl,
                                 user_prompt, reply, err, accepted, retry, msg_hist, snap);
        }
        g_game.hist.push_back({"assistant", reply, pid});
        msg_hist.push_back({"assistant", reply, pid});
    }

    if (!accepted) {
        g_game.game_over = true;
        std::string msg = pid + " failed 3 moves — game aborted. Last error: " + err;
        if (g_web_mode) g_web.push_chat("⚠ " + msg, true, "system");
        dlog("GAME", "AI abort: " + msg);
        return msg;
    }

    if (!g_game.game_over) {
        try {
            sol::protected_function igo = g_game.lua["is_game_over"];
            if (igo.valid()) { auto r = igo(); if (r.valid()) g_game.game_over = r.get<bool>(); }
        } catch (...) {}
    }

    std::string result = pid + " (" + provider_to_str(prov) + "/" + mdl
                       + ") moved. Turn " + std::to_string(g_game.turn_num);
    if (g_game.game_over) {
        std::string winner;
        try { winner = g_game.lua["get_winner"]().get<std::string>(); } catch (...) {}
        result += ". GAME OVER" + (winner.empty() ? "" : " — winner: " + winner);
    }
    return result;
}

// Render g_game display: push to web game board or stdout.
// Web mode: scripts implementing get_display_panels() get structured subpanels
// (collapsible sections in the UI); otherwise the flattened raw board is sent.
static void game_show_display() {
    if (!g_game.active) {
        if (g_web_mode) g_web.push_game_log("(no active game)\n");
        else            std::cout << "(no active game)\n";
        return;
    }
    auto pv = g_game.display_panels();
    if (pv.empty()) return;

    if (g_web_mode) {
        std::string flat;
        for (auto& p : pv) {
            if (!p.title.empty()) flat += "=== " + p.title + " ===\n";
            flat += p.content + "\n";
        }
        bool structured = false;
        try {
            sol::protected_function f = g_game.lua["get_display_panels"];
            structured = f.valid();
        } catch (...) {}
        if (structured) {
            json parr = json::array();
            for (auto& p : pv)
                parr.push_back({{"title", p.title}, {"content", p.content}});
            g_web.set_board_panels(parr.dump(), flat);
        } else {
            g_web.set_board(flat); // fallback: raw board, no subpanels
        }
    } else {
        panels::render(pv);
    }
}

// LLM-rendered game display: ask the LLM to add color + commentary to the raw board.
// Only called when g_cfg.llm_render_game==true and user explicitly requests it.
static void game_llm_render_display() {
    if (!g_game.active) {
        nc_out(C::YLW + "(no active game)\n" + C::R);
        return;
    }
    auto pv = g_game.display_panels();
    std::string raw_board;
    for (auto& p : pv) {
        if (!p.title.empty()) raw_board += "=== " + p.title + " ===\n";
        raw_board += p.content + "\n";
    }
    if (raw_board.empty()) { nc_out(C::YLW + "(no display data)\n" + C::R); return; }

    std::string disp = g_game.display_state();

    std::string sys, prompt;

    if (g_web_mode) {
        sys = R"(You are generating a JavaScript renderer for a board game web UI (dark theme, background #1a2028).

Study the example raw board state provided. Output a single JavaScript arrow function that:
- Takes the raw state string as its only argument
- Returns an HTML string with inline CSS (no external resources, no <html>/<body> tags)
- Parses the raw string to extract scores, turn info, pieces, grid — using regex or string splitting
- Renders a vivid HTML board: colored cells/spans for pieces, <table> for grids, emoji for tokens
- Adds a 🎲 commentary <div> at top (2 sentences describing the current situation, derived from parsed data)
- Uses light text (#ccd6e0) readable on dark background (#1a2028)
- Handles any valid raw state for this game (not just the example)

Output ONLY this exact format — one arrow function, no markdown fences, no explanation:
(raw) => {
  /* parse raw and build HTML */
  return '<div>...</div>';
})";
        prompt = "Game: " + disp.substr(0, 200) + "\n\nExample raw board output to learn from:\n" + raw_board;
    } else {
        sys = R"(You are a board game visual commentator.
Given the raw board state text, output a visually enhanced version using ANSI escape codes for color.
Add a short tactical commentary (2-3 sentences) at the top under a "🎲 Commentary" header.
Use ANSI colors: \033[31m red, \033[32m green, \033[33m yellow, \033[34m blue, \033[35m magenta, \033[36m cyan, \033[1m bold, \033[0m reset.
Highlight important tiles/pieces with color. Keep the layout structure intact.
Output ONLY the enhanced board — no markdown fences, no extra explanation.)";
        prompt = "Game state:\n" + disp + "\n\nRaw board:\n" + raw_board;
    }

    nc_out(C::GRY + "  [display] generating board renderer...\n" + C::R);
    std::string rendered = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                    sys, {}, prompt);
    if (!rendered.empty()) {
        if (g_web_mode) {
            // Strip markdown fences if model wrapped the function
            auto strip_fences = [](std::string s) {
                auto a = s.find("(raw)");
                if (a == std::string::npos) a = s.find("(raw) =>");
                if (a != std::string::npos) s = s.substr(a);
                auto z = s.rfind('}');
                if (z != std::string::npos) s = s.substr(0, z + 1);
                return s;
            };
            std::string js = strip_fences(rendered);
            g_web.set_board_renderer(js); // pushes board_renderer message → browser evals + re-renders
            nc_out(C::GRY + "  [display] renderer ready — board updates are now instant.\n" + C::R);
        } else {
            std::cout << rendered << "\n";
        }
    }
}

// Refine existing renderer with LLM given user instructions.
static void game_llm_refine_renderer(const std::string& instructions) {
    std::string current_js;
    { std::lock_guard<std::mutex> lk(g_web.game_mtx); current_js = g_web.game_board_renderer_js; }
    if (current_js.empty()) {
        nc_out(C::YLW + "  [display] no renderer loaded — use /display first.\n" + C::R);
        return;
    }
    std::string sys = R"(You are modifying an existing JavaScript board renderer for a dark-themed web UI (background #1a2028).
The renderer is an arrow function: (raw) => htmlString.
Apply the user's modification instructions to the renderer while keeping it functional.
Output ONLY the modified arrow function — no markdown fences, no explanation:
(raw) => {
  ...
  return htmlString;
})";
    std::string prompt = "Current renderer:\n" + current_js
                       + "\n\nModification instructions: " + instructions;
    nc_out(C::GRY + "  [display] refining renderer...\n" + C::R);
    std::string rendered = llm_call(g_cfg.design_provider, g_cfg.design_model, sys, {}, prompt);
    if (!rendered.empty()) {
        auto strip_fences = [](std::string s) {
            auto a = s.find("(raw)");
            if (a != std::string::npos) s = s.substr(a);
            auto z = s.rfind('}');
            if (z != std::string::npos) s = s.substr(0, z + 1);
            return s;
        };
        g_web.set_board_renderer(strip_fences(rendered));
        nc_out(C::GRY + "  [display] renderer updated.\n" + C::R);
    }
}

// Save current renderer JS to renderers_path/<script>_<name>.js
static void display_save(const std::string& name) {
    std::string js;
    { std::lock_guard<std::mutex> lk(g_web.game_mtx); js = g_web.game_board_renderer_js; }
    if (js.empty()) { nc_out(C::YLW + "  [display] no renderer to save.\n" + C::R); return; }
    fs::create_directories(g_cfg.renderers_path);
    std::string script = g_game.active ? g_game.script_name : "unknown";
    if (!script.empty() && script.size() > 4) script = script.substr(0, script.size() - 4); // strip .lua
    std::string fname = g_cfg.renderers_path + script + "_" + (name.empty() ? "default" : name) + ".js";
    std::ofstream f(fname);
    if (!f) { nc_out(C::RED + "  [display] could not write " + fname + "\n" + C::R); return; }
    f << js;
    nc_out(C::GRY + "  [display] saved → " + fname + "\n" + C::R);
}

// Load renderer from renderers_path/<name>.js (or full path)
static void display_load(const std::string& name) {
    std::string script = g_game.active ? g_game.script_name : "";
    if (!script.empty() && script.size() > 4) script = script.substr(0, script.size() - 4);
    // Try: as-is, then with renderers_path prefix, then script_name prefix
    std::vector<std::string> candidates = {
        name,
        g_cfg.renderers_path + name,
        g_cfg.renderers_path + name + ".js",
        g_cfg.renderers_path + script + "_" + name + ".js",
    };
    for (auto& path : candidates) {
        std::ifstream f(path);
        if (!f) continue;
        std::string js((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (js.empty()) continue;
        g_web.set_board_renderer(js);
        nc_out(C::GRY + "  [display] loaded → " + path + "\n" + C::R);
        return;
    }
    nc_out(C::RED + "  [display] renderer not found: " + name + "\n" + C::R);
}

// List saved renderers for current game script
static void display_list() {
    std::string script = g_game.active ? g_game.script_name : "";
    if (!script.empty() && script.size() > 4) script = script.substr(0, script.size() - 4);
    if (!fs::exists(g_cfg.renderers_path)) {
        nc_out(C::GRY + "  [display] no renderers directory yet.\n" + C::R); return;
    }
    std::string out = "  [display] saved renderers";
    if (!script.empty()) out += " (for " + script + ")";
    out += ":\n";
    bool found = false;
    for (auto& e : fs::directory_iterator(g_cfg.renderers_path)) {
        if (e.path().extension() != ".js") continue;
        std::string fname = e.path().filename().string();
        if (!script.empty() && fname.rfind(script, 0) != 0) continue;
        out += "    " + fname + "\n";
        found = true;
    }
    if (!found) out += "    (none)\n";
    nc_out(C::GRY + out + C::R);
}

// ─── Design chat ─────────────────────────────────────────────────────────────

// Route @agent prefix
Agent detect_agent(const std::string& input) {
    if (input.rfind("@mechanic", 0) == 0)   return Agent::MECHANIC;
    if (input.rfind("@coder",    0) == 0)   return Agent::CODER;
    if (input.rfind("@balance",  0) == 0)   return Agent::BALANCE;
    if (input.rfind("@playtester",0)== 0)   return Agent::PLAYTESTER;
    if (input.rfind("@sim",      0) == 0)   return Agent::SIM_DIRECTOR;

    return Agent::ORCHESTRATOR; // LLM decides routing via tool calls
}

const std::string& agent_system_prompt(Agent a) {
    static const std::string empty;
    switch (a) {
        case Agent::ORCHESTRATOR: return PROMPT_ORCHESTRATOR_BASE;
        case Agent::MECHANIC:     return PROMPT_MECHANIC;
        case Agent::CODER:        return PROMPT_CODER;
        case Agent::SIM_DIRECTOR: return PROMPT_SIM_DIRECTOR;
        case Agent::BALANCE:      return PROMPT_BALANCE;
        case Agent::PLAYTESTER:   return PROMPT_PLAYTESTER;
        default:                  return empty;
    }
}

// Forward declarations (defined after game session helpers)
static std::string game_advance_turn_direct();
static void        game_show_display();

// Process a human move from GAME panel or /api/game_input.
// After each human move, auto-advances AI turns until it's the human's turn again.
static void process_game_input(const std::string& input) {
    auto glog = [](const std::string& s) {
        if (g_web_mode) g_web.push_game_log(s);
        else            std::cout << s;
    };

    if (!g_game.active) { glog("No game loaded. Ask the assistant to start one.\n"); return; }
    if (g_game.game_over) { glog("Game over.\n"); return; }

    // Determine active player
    std::string pid, ptype;
    try {
        sol::protected_function gap = g_game.lua["get_active_player"];
        if (!gap.valid()) { glog("Script missing get_active_player.\n"); return; }
        auto res = gap();
        if (res.valid()) {
            sol::table t = res;
            pid   = t.get_or<std::string>("id",   "");
            ptype = t.get_or<std::string>("type", "AI");
        }
    } catch (const std::exception& e) {
        glog(std::string("[LUA] ") + e.what() + "\n");
        return;
    }

    // Check if it's a human slot
    bool is_human = (ptype == "HUMAN");
    for (auto& slot : g_game.players)
        if ((slot.id == pid) && slot.is_human) { is_human = true; break; }

    if (!is_human) {
        glog("Not your turn — AI is playing.\n");
        return;
    }

    // Apply human move — snapshot first so a script that mutates state before
    // validating doesn't leave it half-applied on an invalid move.
    std::string saved_snap = g_game.snapshot();
    bool move_ok  = false;
    bool move_end = false;
    std::string move_err;
    try {
        sol::protected_function phm = g_game.lua["process_human_move"];
        auto pr = phm(input);
        if (pr.valid()) {
            sol::table r = pr;
            move_ok  = r["success"].get_or(false);
            move_end = r["end_game"].get_or(false);
            if (!move_ok) move_err = r["error"].get_or(std::string("invalid move"));
        } else {
            sol::error se = pr; move_err = se.what();
        }
    } catch (const std::exception& e) { move_err = e.what(); }

    if (!move_ok) {
        if (!saved_snap.empty()) {
            try { g_game.lua["restore_state"](saved_snap); } catch (...) {}
        }
        glog("Invalid move: " + move_err + "\n");
        return;
    }

    g_game.game_over = move_end;
    g_game.turn_num++;

    // Log
    std::string snap;
    try { snap = g_game.lua["get_state_snapshot"]().get<std::string>(); } catch (...) {}
    append_turn_to_jsonl(g_game.session_file, pid, "HUMAN", "human", "human",
                         input, input, "", true, 0, {}, snap);
    g_game.hist.push_back({"system", "Human " + pid + " played: " + input, pid});

    game_show_display();

    // Auto-advance AI turns — capped like the human_move tool, so a script that
    // never returns a human turn can't hang the main thread forever.
    int ai_safety = 0;
    while (!g_game.game_over && ai_safety < 50) {
        ai_safety++;
        std::string npid, nptype;
        try {
            auto res = g_game.lua["get_active_player"]();
            if (res.valid()) {
                sol::table t = res;
                npid   = t.get_or<std::string>("id",   "");
                nptype = t.get_or<std::string>("type", "AI");
            }
        } catch (...) { break; }

        bool np_human = (nptype == "HUMAN");
        for (auto& slot : g_game.players)
            if ((slot.id == npid) && slot.is_human) { np_human = true; break; }
        if (np_human) break;

        std::string result = game_advance_turn_direct();
        say(Agent::SIM_DIRECTOR, "\033[90m[AI: " + npid + "] " + result + "\033[0m");
        game_show_display();

        try {
            sol::protected_function igo = g_game.lua["is_game_over"];
            if (igo.valid()) {
                auto r = igo();
                if (r.valid()) g_game.game_over = r.get<bool>();
            }
        } catch (...) {}
    }

    if (ai_safety >= 50 && !g_game.game_over) {
        g_game.game_over = true;
        std::string smsg = "Safety limit: 50 AI turns without human input — game aborted";
        nc_err(C::YLW + smsg + C::R + "\n");
        if (g_web_mode) g_web.push_chat("⚠ " + smsg, true, "system");
    }

    if (g_game.game_over) {
        std::string winner;
        try { winner = g_game.lua["get_winner"]().get<std::string>(); } catch (...) {}
        std::string msg = "\n[GAME OVER]";
        if (!winner.empty()) msg += " Winner: " + winner;
        msg += "\n";
        if (g_web_mode) g_web.push_game_log(msg);
        else            std::cout << msg;
        say(Agent::SIM_DIRECTOR, "Game over." + (winner.empty() ? "" : " Winner: " + winner));
    }
}

// Strip @agent prefix from input
std::string strip_prefix(const std::string& input) {
    auto pos = input.find(' ');
    if (pos == std::string::npos) return "";
    return input.substr(pos + 1);
}

// ─── Web search (shared by CODER + ORCHESTRATOR) ─────────────────────────────

static std::string http_get_simple(const std::string& url,
                                    const std::vector<std::string>& headers) {
    CURL* c = make_curl();
    if (!c) return "";
    std::string body;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "meeple/1.0");
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    struct curl_slist* hl = nullptr;
    for (auto& h : headers) hl = curl_slist_append(hl, h.c_str());
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION,
        +[](char* p, size_t s, size_t n, void* u) -> size_t {
            static_cast<std::string*>(u)->append(p, s*n); return s*n; });
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_perform(c);
    if (hl) curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    return body;
}

// Returns list of model names available in local Ollama instance.
// Cached after first successful call (Ollama model list rarely changes mid-session).
static std::vector<std::string> get_ollama_models() {
    static std::vector<std::string> cache;
    static bool fetched = false;
    if (fetched) return cache;
    fetched = true;
    std::string body = http_get_simple(ollama_baseUrl + "/api/tags", {});
    if (body.empty()) return cache;
    try {
        json j = json::parse(body);
        for (auto& m : j.value("models", json::array()))
            if (m.contains("name")) cache.push_back(m["name"].get<std::string>());
    } catch (...) {}
    return cache;
}

static std::string web_search_execute(const std::string& query) {
    if (query.empty()) return R"({"error":"query required"})";

    // URL-encode query
    CURL* ce = curl_easy_init();
    char* enc = ce ? curl_easy_escape(ce, query.c_str(), (int)query.size()) : nullptr;
    std::string q = enc ? enc : query;
    if (enc) curl_free(enc);
    if (ce) curl_easy_cleanup(ce);

    json results = json::array();
    std::string provider_used;

    if (!brave_key.empty()) {
        // Brave Search API (better results, requires free API key)
        provider_used = "brave";
        std::string url = "https://api.search.brave.com/res/v1/web/search?q=" + q + "&count=5";
        std::string resp = http_get_simple(url, {
            "X-Subscription-Token: " + brave_key,
            "Accept: application/json"
        });
        try {
            auto r = json::parse(resp);
            for (auto& item : r["web"]["results"]) {
                results.push_back({{"title",   item.value("title","")},
                                   {"snippet", item.value("description","")},
                                   {"url",     item.value("url","")}});
                if ((int)results.size() >= 5) break;
            }
        } catch (...) {}
    } else {
        // DuckDuckGo Instant Answer API — no key required
        provider_used = "duckduckgo";
        std::string url = "https://api.duckduckgo.com/?q=" + q
                        + "&format=json&no_html=1&skip_disambig=1&t=meeple";
        std::string resp = http_get_simple(url, {});
        try {
            auto r = json::parse(resp);
            std::string abs = r.value("AbstractText", "");
            if (!abs.empty())
                results.push_back({{"title","Abstract"},
                                   {"snippet", abs},
                                   {"url", r.value("AbstractURL","")}});
            for (auto& t : r.value("RelatedTopics", json::array())) {
                if (!t.is_object() || !t.contains("Text")) continue;
                std::string txt = t.value("Text","");
                results.push_back({{"title",   txt.substr(0, std::min((int)txt.size(), 80))},
                                   {"snippet", txt},
                                   {"url",     t.value("FirstURL","")}});
                if ((int)results.size() >= 5) break;
            }
        } catch (...) {}
    }

    nc_out(C::GRY + "  [web_search] " + provider_used
           + " \"" + query + "\" → " + std::to_string(results.size()) + " results\n" + C::R);

    return json{{"provider", provider_used}, {"query", query},
                {"count", (int)results.size()}, {"results", results}}.dump();
}

static const ToolDef TOOL_WEB_SEARCH = {
    "web_search",
    "Search the web for information. Use for: board game rules, BGG data, Lua documentation, "
    "game mechanics research. Returns top results from DuckDuckGo (or Brave if brave_key is set).",
    R"({"type":"object","required":["query"],"properties":{"query":{"type":"string","description":"Search query"}}})"
};

// ─── CODER tool calling ───────────────────────────────────────────────────────

// POSIX shell single-quote: wraps in '...' and escapes embedded quotes.
// MANDATORY for any LLM-supplied string interpolated into a shell command.
static std::string sh_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else           out += c;
    }
    out += "'";
    return out;
}

// Find the end of a Lua function. `start` points at the "function" keyword.
// Returns index just past the matching `end`, or std::string::npos.
// Handles: short/long strings, line/long comments, and block keywords.
// Keyword accounting: function/if/repeat open; for/while open but their `do`
// is consumed without counting (otherwise loops double-count); standalone
// `do` opens; end/until close. then/else/elseif never counted.
static size_t lua_function_end(const std::string& src, size_t start) {
    size_t i = start;
    int  depth      = 0;
    bool in_str     = false; char sc = 0;
    bool in_long    = false; int  long_lvl = 0;
    bool pending_do = false; // saw for/while, its `do` is already accounted

    auto isword = [&](const char* kw) -> bool {
        size_t n = strlen(kw);
        if (src.compare(i, n, kw) != 0) return false;
        char b = (i > 0) ? src[i-1] : ' ';
        char a = (i + n < src.size()) ? src[i+n] : ' ';
        if (std::isalnum((unsigned char)b) || b == '_') return false;
        if (std::isalnum((unsigned char)a) || a == '_') return false;
        return true;
    };

    while (i < src.size()) {
        if (in_long) {
            if (src[i] == ']') {
                size_t eq = 0, q = i + 1;
                while (q < src.size() && src[q] == '=') { eq++; q++; }
                if (q < src.size() && src[q] == ']' && (int)eq == long_lvl) {
                    in_long = false; i = q + 1; continue;
                }
            }
            i++; continue;
        }
        if (in_str) {
            if (src[i] == '\\') { i += 2; continue; }
            if (src[i] == sc) in_str = false;
            i++; continue;
        }
        // comments: --... or --[=[...]=]
        if (src[i] == '-' && i + 1 < src.size() && src[i+1] == '-') {
            size_t q = i + 2;
            if (q < src.size() && src[q] == '[') {
                size_t eq = 0, r = q + 1;
                while (r < src.size() && src[r] == '=') { eq++; r++; }
                if (r < src.size() && src[r] == '[') {
                    in_long = true; long_lvl = (int)eq; i = r + 1; continue;
                }
            }
            while (i < src.size() && src[i] != '\n') i++;
            continue;
        }
        // long string [=*[
        if (src[i] == '[') {
            size_t eq = 0, q = i + 1;
            while (q < src.size() && src[q] == '=') { eq++; q++; }
            if (q < src.size() && src[q] == '[') {
                in_long = true; long_lvl = (int)eq; i = q + 1; continue;
            }
        }
        if (src[i] == '"' || src[i] == '\'') { in_str = true; sc = src[i]; i++; continue; }

        if (isword("function")) { depth++; pending_do = false; i += 8; continue; }
        if (isword("if"))       { depth++; i += 2; continue; }
        if (isword("for"))      { depth++; pending_do = true; i += 3; continue; }
        if (isword("while"))    { depth++; pending_do = true; i += 5; continue; }
        if (isword("repeat"))   { depth++; i += 6; continue; }
        if (isword("do")) {
            if (pending_do) pending_do = false; // do of for/while — already counted
            else            depth++;            // standalone do...end block
            i += 2; continue;
        }
        if (isword("until")) { depth--; i += 5; if (depth == 0) return i; continue; }
        if (isword("end"))   { depth--; i += 3; if (depth == 0) return i; continue; }
        i++;
    }
    return std::string::npos;
}

// Path security: only scripts/ and sessions/ allowed, no traversal
static bool coder_path_ok(const std::string& p) {
    if (p.empty() || p[0] == '/') return false;
    if (p.find("..") != std::string::npos) return false;
    return true; // any relative path in cwd is fine for reading; write_file still requires approval
}

static bool coder_write_path_ok(const std::string& p) {
    if (p.empty() || p[0] == '/') return false;
    if (p.find("..") != std::string::npos) return false;
    for (auto& pfx : {"scripts/", "sessions/"})
        if (p.size() >= std::strlen(pfx) && p.substr(0, std::strlen(pfx)) == pfx) return true;
    return false;
}

// Approval prompt for confirm/danger tier tools
static bool coder_approve(const std::string& label) {
    if (g_web_mode) return g_web.wait_approval("[CODER] " + label);
    std::cout << C::YLW << "\n[CODER] " << label << "\n  Approve? [y/N] " << C::R;
    std::string ans;
    std::getline(std::cin, ans);
    return !ans.empty() && (ans[0] == 'y' || ans[0] == 'Y');
}

// Execute a design tool call. Returns JSON result string.
static std::string coder_execute(const std::string& name, const std::string& args_json) {
    json a;
    try { a = json::parse(args_json); } catch (...) { a = json::object(); }

    auto err = [](const std::string& msg) { return json{{"error", msg}}.dump(); };
    auto ok  = [](const std::string& msg) { return json{{"ok", true}, {"result", msg}}.dump(); };

    // ── read_file ─────────────────────────────────────────────────────────────
    if (name == "read_file") {
        std::string path = a.value("path", "");
        if (!coder_path_ok(path)) return err("path not allowed: " + path);
        std::ifstream f(path);
        if (!f.is_open()) return err("file not found: " + path);
        std::string content((std::istreambuf_iterator<char>(f)),
                             std::istreambuf_iterator<char>());
        nc_out(C::GRY + "  [tool] read_file(" + path + ") → " + std::to_string(content.size()) + " bytes\n" + C::R);
        return json{{"ok", true}, {"path", path}, {"content", content}}.dump();
    }

    // ── list_scripts ──────────────────────────────────────────────────────────
    if (name == "list_scripts") {
        std::string dir = a.value("dir", g_cfg.scripts_path);
        if (!dir.empty() && dir.back() != '/') dir += '/';
        json files = json::array();
        try {
            for (auto& e : fs::directory_iterator(dir)) {
                if (!e.is_regular_file()) continue;
                auto fn = e.path().filename().string();
                if (fn.empty() || fn[0] == '.') continue; // skip hidden files
                if (e.path().extension() != ".lua") continue;
                files.push_back(fn);
            }
        } catch (...) {}
        std::sort(files.begin(), files.end());
        nc_out(C::GRY + "  [tool] list_scripts → " + std::to_string(files.size()) + " files\n" + C::R);
        return json{{"ok", true}, {"files", files}}.dump();
    }

    // ── find_definition ───────────────────────────────────────────────────────
    if (name == "find_definition") {
        std::string sym = a.value("symbol", "");
        if (sym.empty()) return err("symbol required");
        std::string cmd = "grep -rn --include='*.lua' " + sh_quote("function " + sym) + " "
                        + sh_quote(g_cfg.scripts_path) + " 2>/dev/null | head -20";
        FILE* pipe = popen(cmd.c_str(), "r");
        std::string result;
        if (pipe) {
            char buf[256];
            while (fgets(buf, sizeof(buf), pipe)) result += buf;
            pclose(pipe);
        }
        nc_out(C::GRY + "  [tool] find_definition(" + sym + ")\n" + C::R);
        return json{{"ok", true}, {"symbol", sym}, {"matches", result}}.dump();
    }

    // ── read_function ─────────────────────────────────────────────────────────
    if (name == "read_function") {
        std::string path = a.value("path", "");
        std::string fname = a.value("name", "");
        if (!coder_path_ok(path)) return err("path not allowed: " + path);
        if (fname.empty()) return err("name required");
        std::ifstream fin(path);
        if (!fin.is_open()) return err("file not found: " + path);
        std::string content((std::istreambuf_iterator<char>(fin)),
                             std::istreambuf_iterator<char>());
        // Find "function <name>" — supports both "function foo()" and "local function foo()"
        std::string needle = "function " + fname;
        size_t start = content.find(needle);
        if (start == std::string::npos) return err("function '" + fname + "' not found in " + path);
        size_t pos = lua_function_end(content, start);
        if (pos == std::string::npos)
            return err("could not find end of function '" + fname + "' in " + path);
        std::string body = content.substr(start, pos - start);
        nc_out(C::GRY + "  [tool] read_function(" + fname + ") → " + std::to_string(body.size()) + " bytes\n" + C::R);
        return json{{"ok", true}, {"name", fname}, {"body", body}}.dump();
    }

    // ── search_lua ────────────────────────────────────────────────────────────
    if (name == "search_lua") {
        std::string pattern = a.value("pattern", "");
        if (pattern.empty()) return err("pattern required");
        std::string cmd = "grep -rn --include='*.lua' " + sh_quote(pattern) + " "
                        + sh_quote(g_cfg.scripts_path) + " 2>/dev/null | head -30";
        FILE* pipe = popen(cmd.c_str(), "r");
        std::string result;
        if (pipe) {
            char buf[256];
            while (fgets(buf, sizeof(buf), pipe)) result += buf;
            pclose(pipe);
        }
        nc_out(C::GRY + "  [tool] search_lua('" + pattern + "')\n" + C::R);
        return json{{"ok", true}, {"pattern", pattern}, {"matches", result}}.dump();
    }

    // ── check_lua_syntax ──────────────────────────────────────────────────────
    if (name == "check_lua_syntax") {
        std::string code = a.value("code", "");
        if (code.empty()) return err("code required");
        // Write to temp file
        std::string tmp = "/tmp/meeple_syntax_check_" + std::to_string(::getpid()) + ".lua";
        { std::ofstream tf(tmp); tf << code; }
        std::string cmd = "luajit -bl " + sh_quote(tmp) + " /dev/null 2>&1";
        FILE* pipe = popen(cmd.c_str(), "r");
        std::string result;
        int status = -1;
        if (pipe) {
            char buf[256];
            while (fgets(buf, sizeof(buf), pipe)) result += buf;
            status = pclose(pipe);
        }
        ::unlink(tmp.c_str());
        // Use the luajit exit code — substring-matching "error" in the bytecode
        // listing false-positives on identifiers containing the word.
        bool clean = (status == 0);
        nc_out(C::GRY + "  [tool] check_lua_syntax → " + std::string(clean ? "OK" : "ERRORS") + "\n" + C::R);
        return json{{"ok", clean}, {"output", result}}.dump();
    }

    // ── write_file (confirm) ──────────────────────────────────────────────────
    if (name == "write_file") {
        std::string path    = a.value("path", "");
        std::string content = a.value("content", "");
        if (!coder_write_path_ok(path)) return err("write path not allowed (must be scripts/ or sessions/): " + path);
        bool exists = fs::exists(path);
        std::string label = std::string(exists ? "OVERWRITE" : "CREATE") + " " + path
                          + " (" + std::to_string(content.size()) + " bytes)";
        if (!coder_approve(label)) return err("user rejected write_file");
        // Create parent dirs
        fs::path fp(path);
        if (fp.has_parent_path()) fs::create_directories(fp.parent_path());
        std::ofstream f(path);
        if (!f.is_open()) return err("cannot open for writing: " + path);
        f << content;
        nc_out(C::GRN + "  [tool] write_file → " + path + C::R + "\n");
        return ok("written " + path);
    }

    // ── str_replace (confirm) ─────────────────────────────────────────────────
    if (name == "str_replace") {
        std::string path       = a.value("path", "");
        std::string old_string = a.value("old_string", "");
        std::string new_string = a.value("new_string", "");
        if (!coder_write_path_ok(path)) return err("write path not allowed (must be scripts/ or sessions/): " + path);
        if (old_string.empty()) return err("old_string required");
        std::ifstream fin(path);
        if (!fin.is_open()) return err("file not found: " + path);
        std::string content((std::istreambuf_iterator<char>(fin)),
                             std::istreambuf_iterator<char>());
        fin.close();
        size_t pos = content.find(old_string);
        if (pos == std::string::npos) return err("old_string not found in " + path);
        // Check uniqueness
        if (content.find(old_string, pos + 1) != std::string::npos)
            return err("old_string is not unique — provide more context");
        // Build a readable diff preview: first 3 non-empty lines of old and new
        auto first_lines = [](const std::string& s, int n) {
            std::string out; int count = 0; size_t i = 0;
            while (i < s.size() && count < n) {
                size_t nl = s.find('\n', i);
                std::string line = s.substr(i, nl == std::string::npos ? s.size() - i : nl - i);
                if (!line.empty() && line.find_first_not_of(" \t") != std::string::npos) {
                    out += "  " + line + "\n"; count++;
                }
                if (nl == std::string::npos) break;
                i = nl + 1;
            }
            return out;
        };
        std::string label = "PATCH " + path
            + "\n--- REMOVE:\n" + first_lines(old_string, 3)
            + "+++ ADD:\n"     + first_lines(new_string, 3);
        if (!coder_approve(label)) return err("user rejected str_replace");
        content.replace(pos, old_string.size(), new_string);
        std::ofstream fout(path);
        fout << content;
        nc_out(C::GRN + "  [tool] str_replace → " + path + C::R + "\n");
        return ok("replaced in " + path);
    }

    // ── delete_file (danger) ──────────────────────────────────────────────────
    if (name == "delete_file") {
        std::string path = a.value("path", "");
        if (!coder_write_path_ok(path)) return err("write path not allowed (must be scripts/ or sessions/): " + path);
        std::string label = "DELETE " + path + " (PERMANENT)";
        if (!coder_approve("WARNING: " + label)) return err("user rejected delete_file");
        // Second confirmation for danger tier
        std::string confirm;
        if (g_web_mode) {
            confirm = g_web.wait_input("Type the filename to confirm deletion: " + path);
        } else {
            std::cout << C::RED << "  [danger] Type the filename to confirm deletion: " << C::R;
            std::getline(std::cin, confirm);
        }
        fs::path fp(path);
        if (confirm != fp.filename().string()) return err("filename mismatch — deletion cancelled");
        std::error_code ec;
        fs::remove(path, ec);
        if (ec) return err("delete failed: " + ec.message());
        nc_out(C::GRN + "  [tool] delete_file → " + path + " deleted\n" + C::R);
        return ok("deleted " + path);
    }

    // ── test_script ───────────────────────────────────────────────────────────
    if (name == "test_script") {
        std::string path = a.value("path", "");
        std::string code = a.value("code", "");
        if (path.empty()) return err("path required");
        if (!fs::exists(path)) return err("file not found: " + path);
        // Fresh Lua state — no pollution from previous calls
        sol::state lua;
        lua.open_libraries(sol::lib::base, sol::lib::package,
                           sol::lib::string, sol::lib::table,
                           sol::lib::math,   sol::lib::os,
                           sol::lib::io);
        lua["package"]["path"] = make_lua_lib_path() + lua["package"]["path"].get_or(std::string(""));
        // Capture print output
        std::string captured;
        lua.set_function("print", [&](sol::variadic_args va) {
            for (auto v : va) {
                if (v.is<std::string>())  captured += v.as<std::string>() + "\t";
                else if (v.is<int>())     captured += std::to_string(v.as<int>()) + "\t";
                else if (v.is<double>())  captured += std::to_string(v.as<double>()) + "\t";
                else                      captured += "(value)\t";
            }
            captured += "\n";
        });
        try {
            auto load_r = lua.script_file(path, sol::script_pass_on_error);
            if (!load_r.valid()) {
                sol::error e = load_r;
                return json{{"ok", false}, {"error", "load failed: " + std::string(e.what())}}.dump();
            }
            if (!code.empty()) {
                auto run_r = lua.script(code, sol::script_pass_on_error);
                if (!run_r.valid()) {
                    sol::error e = run_r;
                    return json{{"ok", false}, {"error", std::string(e.what())}, {"output", captured}}.dump();
                }
            }
            nc_out(C::GRY + "  [tool] test_script(" + path + ") → OK\n" + C::R);
            return json{{"ok", true}, {"output", captured.empty() ? "(no output)" : captured}}.dump();
        } catch (const std::exception& e) {
            return json{{"ok", false}, {"error", e.what()}, {"output", captured}}.dump();
        }
    }

    // ── validate_script ───────────────────────────────────────────────────────
    // Loads the script in a fresh Lua state and exercises the critical interface
    // functions in dependency order. Returns per-function ok/missing/error.
    if (name == "validate_script") {
        std::string path = a.value("path", "");
        if (path.empty()) return err("path required");
        if (!fs::exists(path)) return err("file not found: " + path);

        sol::state lua;
        lua.open_libraries(sol::lib::base, sol::lib::package,
                           sol::lib::string, sol::lib::table,
                           sol::lib::math,   sol::lib::os,
                           sol::lib::io);
        lua["package"]["path"] = make_lua_lib_path() + lua["package"]["path"].get_or(std::string(""));
        lua.set_function("print", [](sol::variadic_args) {});

        auto lr = lua.script_file(path, sol::script_pass_on_error);
        if (!lr.valid()) {
            sol::error e = lr;
            nc_out(C::GRY + "  [tool] validate_script(" + path + ") → LOAD FAILED\n" + C::R);
            return json{{"ok", false}, {"load_error", e.what()},
                        {"hint", "script does not even load — fix syntax/require errors first"}}.dump();
        }

        json results = json::object();
        bool all_ok = true;
        // expect: "" = any result, "string"/"table"/"boolean" = checked return type
        auto check = [&](const char* fn, const char* expect,
                         std::function<sol::protected_function_result(sol::protected_function&)> call) {
            sol::protected_function f = lua[fn];
            if (!f.valid()) { results[fn] = "missing"; all_ok = false; return; }
            try {
                auto r = call(f);
                if (!r.valid()) {
                    sol::error e = r;
                    results[fn] = std::string("error: ") + e.what();
                    all_ok = false;
                    return;
                }
                std::string ex = expect;
                if (ex == "string"  && !r.get<sol::object>().is<std::string>()) {
                    results[fn] = "error: expected string return"; all_ok = false; return;
                }
                if (ex == "table"   && !r.get<sol::object>().is<sol::table>()) {
                    results[fn] = "error: expected table return"; all_ok = false; return;
                }
                if (ex == "boolean" && !r.get<sol::object>().is<bool>()) {
                    results[fn] = "error: expected boolean return"; all_ok = false; return;
                }
                results[fn] = "ok";
            } catch (const std::exception& e) {
                results[fn] = std::string("error: ") + e.what();
                all_ok = false;
            }
        };

        // Dependency order: info → init state → state-dependent reads
        check("get_game_info",          "table",   [](sol::protected_function& f){ return f(); });
        check("generate_initial_state", "",        [](sol::protected_function& f){ return f(2); });
        check("get_status_for_ai",      "string",  [](sol::protected_function& f){ return f(); });
        check("is_game_over",           "boolean", [](sol::protected_function& f){ return f(); });

        nc_out(C::GRY + "  [tool] validate_script(" + path + ") → "
               + (all_ok ? "ALL OK" : "FAILURES") + "\n" + C::R);
        return json{{"ok", all_ok}, {"results", results}}.dump();
    }

    // ── web_search ────────────────────────────────────────────────────────────
    if (name == "web_search") {
        std::string q = a.value("query", "");
        return web_search_execute(q);
    }

    return err("unknown tool: " + name);
}

// Build the standard CODER tool set
static std::vector<ToolDef> make_coder_tools() {
    return {
        {"read_file",
         "Read any file in the project directory. Accepts any relative path: scripts/my_game.lua, carte.md, regolamento.txt, sessions/log.jsonl, etc.",
         R"({"type":"object","required":["path"],"properties":{"path":{"type":"string","description":"Relative path from project root, e.g. 'scripts/my_game.lua' or 'carte.md'"}}})"},
        {"list_scripts",
         "List all Lua scripts in the scripts directory.",
         R"RAW({"type":"object","properties":{"dir":{"type":"string","description":"Directory to list (default: scripts/)"}}})RAW"},
        {"find_definition",
         "Find where a Lua function is defined in the scripts folder (grep-based).",
         R"({"type":"object","required":["symbol"],"properties":{"symbol":{"type":"string","description":"Function name to search"}}})"},
        {"read_function",
         "Read a single Lua function body from a script by name. Much more efficient than read_file for targeted edits — use this instead of read_file when you need only one function.",
         R"({"type":"object","required":["path","name"],"properties":{"path":{"type":"string","description":"Script path, e.g. scripts/my_game.lua"},"name":{"type":"string","description":"Exact function name, e.g. resolve_trick"}}})"},
        {"search_lua",
         "Search for any pattern in Lua scripts (grep). Use for finding usages, constants, etc.",
         R"({"type":"object","required":["pattern"],"properties":{"pattern":{"type":"string","description":"grep pattern"}}})"},
        {"check_lua_syntax",
         "Check a Lua code string for syntax errors using luajit. Always call before write_file.",
         R"({"type":"object","required":["code"],"properties":{"code":{"type":"string"}}})"},
        {"write_file",
         "Create or overwrite a Lua script. REQUIRES USER APPROVAL. Always check syntax first.",
         R"({"type":"object","required":["path","content"],"properties":{"path":{"type":"string"},"content":{"type":"string"}}})"},
        {"str_replace",
         "Surgically edit an existing script by replacing exact text. REQUIRES USER APPROVAL. old_string must be unique.",
         R"({"type":"object","required":["path","old_string","new_string"],"properties":{"path":{"type":"string"},"old_string":{"type":"string","description":"Exact text to replace — must be unique in file"},"new_string":{"type":"string"}}})"},
        {"delete_file",
         "Delete a script file permanently. REQUIRES USER APPROVAL + filename confirmation.",
         R"({"type":"object","required":["path"],"properties":{"path":{"type":"string"}}})"},
        {"test_script",
         "Load a Lua script into a fresh isolated Lua state and run test code against it. "
         "Use after str_replace or write_file to verify functions work correctly before reporting done. "
         "Example: load the script then call generate_initial_state(2) and print get_display_state().",
         R"({"type":"object","required":["path"],"properties":{"path":{"type":"string","description":"Script to load, e.g. scripts/my_game.lua"},"code":{"type":"string","description":"Lua code to run after loading, e.g. \"generate_initial_state(2); print(get_display_state())\"."}}})"},
        {"validate_script",
         "Validate a game script's critical interface in one call: loads the script fresh, then runs "
         "get_game_info(), generate_initial_state(2), get_status_for_ai(), is_game_over() in order and "
         "checks return types. MANDATORY before presenting any new or modified script to the user. "
         "Returns per-function ok/missing/error.",
         R"({"type":"object","required":["path"],"properties":{"path":{"type":"string","description":"Script to validate, e.g. scripts/my_game.lua"}}})"},
        TOOL_WEB_SEARCH,
    };
}

// Build the full prompt for CODER: injects scripts listing + active script content.
// is_modification: true = patch existing; false = new script from scratch.
// Read a text file fully (up to max_bytes). Returns "" on error.
static std::string read_text_file(const std::string& path, size_t max_bytes = 80*1024) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return "";
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (s.size() > max_bytes) s = s.substr(0, max_bytes) + "\n...[truncated]\n";
    return s;
}

static std::string build_coder_prompt(const std::string& task, bool is_modification = true) {
    std::string ctx;

    // Always list scripts directory so CODER knows what exists
    ctx += "Scripts directory (" + g_cfg.scripts_path + "):\n";
    try {
        if (fs::exists(g_cfg.scripts_path)) {
            for (const auto& e : fs::directory_iterator(g_cfg.scripts_path)) {
                if (e.is_regular_file() && e.path().extension() == ".lua")
                    ctx += "  " + e.path().filename().string() + "\n";
            }
        } else {
            ctx += "  (empty)\n";
        }
    } catch (...) { ctx += "  (error listing)\n"; }

    // Inject .md files from the project directory (parent of scripts/).
    // Critical for providers without tool support (Gemini/Ollama): CODER cannot
    // call read_file, so card/rule data must be in the prompt.
    try {
        fs::path project_dir = fs::path(g_cfg.scripts_path).parent_path();
        if (project_dir.empty() || project_dir == ".") project_dir = fs::current_path();
        std::vector<std::pair<std::string, std::string>> docs; // {name, content}
        if (fs::exists(project_dir)) {
            for (const auto& e : fs::directory_iterator(project_dir)) {
                if (!e.is_regular_file()) continue;
                auto ext = e.path().extension().string();
                if (ext != ".md" && ext != ".txt") continue;
                auto name = e.path().filename().string();
                if (name.find("design_history") != std::string::npos) continue;
                auto sz = e.file_size();
                if (sz == 0 || sz > 120*1024) continue;
                std::string content = read_text_file(e.path().string());
                if (!content.empty()) docs.push_back({name, content});
            }
        }
        if (!docs.empty()) {
            ctx += "\nProject documents — USE THESE AS SOURCE OF TRUTH for card names, values, powers:\n";
            for (auto& [name, content] : docs)
                ctx += "\n=== " + name + " ===\n" + content + "\n=== end " + name + " ===\n";
        }
    } catch (...) {}

    // Tell CODER which script to work on — let it use read_file to fetch content
    if (!g_cfg.active_script.empty()) {
        ctx += "\nActive script: " + g_cfg.active_script + "\n";
        if (is_modification) {
            ctx += "Call read_file(\"" + g_cfg.scripts_path + g_cfg.active_script + "\") first to read its content, "
                   "then use str_replace for targeted changes. "
                   "Do NOT create a new file with a different name.\n";
        }
    } else {
        ctx += "\nNo active script set. Use write_file to create a new script in scripts/.\n";
    }

    ctx += std::string("\n") + (is_modification ? "Modification request" : "Task") + ": " + task;
    return ctx;
}

// Dispatch CODER agent through tool loop (OpenAI/Claude/OpenRouter).
// Falls back to plain llm_call for Ollama/Gemini (no tool support).
static std::string coder_llm_call(const std::vector<Message>& history, const std::string& prompt) {
    auto tools = make_coder_tools();
    auto exec  = [](const std::string& n, const std::string& a) { return coder_execute(n, a); };

    switch (g_cfg.design_provider) {
        case AIProvider::CLAUDE:
            return claude_tool_loop(PROMPT_CODER, history, prompt,
                                    claude_model, tools, exec);
        case AIProvider::OPENAI:
            return openai_tool_loop(openai_baseUrl, openai_api_key,
                                    openai_model, PROMPT_CODER,
                                    history, prompt, tools, exec);
        case AIProvider::OPENROUTER:
            return openai_tool_loop(openrouter_baseUrl, openrouter_api_key,
                                    g_cfg.design_model, PROMPT_CODER,
                                    history, prompt, tools, exec);
        default:
            // Ollama / Gemini: tool calling not supported, plain call
            return llm_call(g_cfg.design_provider, g_cfg.design_model,
                            PROMPT_CODER, history, prompt);
    }
}

// ─── Orchestrator tool calling ───────────────────────────────────────────────

static std::vector<ToolDef> make_orchestrator_tools() {
    return {
    {
        "ask_clarification",
        "Ask the user a question when their intent is ambiguous.",
        R"RAW({"type":"object","required":["question"],"properties":{"question":{"type":"string","description":"The question to ask the user. Be concise."}}})RAW"
    },
    {
        "update_designer_profile",
        "Persist a preference, constraint, or style note about this designer. Call this whenever the user reveals something about their design taste, target audience, constraints, or working style. Notes accumulate globally across all projects.",
        R"RAW({"type":"object","required":["note"],"properties":{"note":{"type":"string","description":"One concise sentence, e.g. 'Prefers asymmetric mechanics over symmetric ones' or 'Target: 2 players, 45 minutes max'"}}})RAW"
    },
    {
        "read_document",
        "Read a document file from the current project folder and return its text content. Supports .txt .md .lua .json .pdf .docx .pptx .xlsx. Use when the user asks you to read, analyze, or summarize a specific file they have in their project folder.",
        R"RAW({"type":"object","required":["filename"],"properties":{"filename":{"type":"string","description":"Filename relative to the project folder, e.g. 'regolamento.docx' or 'cards.xlsx'. No path traversal."}}})RAW"
    },
    {
        "write_project_file",
        "Write a text file in the project folder. Use for design documents, card lists, rules summaries, notes — any .md or .txt file. NOT for Lua scripts (use @coder for those). Requires user approval.",
        R"RAW({"type":"object","required":["filename","content"],"properties":{"filename":{"type":"string","description":"Filename relative to project folder, e.g. 'regolamento.md' or 'docs/carte.md'. Only .md and .txt allowed."},"content":{"type":"string","description":"Full text content to write."}}})RAW"
    },
    {
        "view_document",
        "Display a document file in the web UI right panel as formatted text. Use when the user asks to view or read a .md or .txt file directly in the interface. Call this to open a document in the side panel so the user can read it without leaving MeepleMind.",
        R"RAW({"type":"object","required":["filename"],"properties":{"filename":{"type":"string","description":"Filename relative to project folder, e.g. 'regolamento.md' or 'docs/carte.md'."}}})RAW"
    },
    {
        "close_document",
        "Close the document panel (right panel). Use after the user is done reading, or when switching back to the game view.",
        R"RAW({"type":"object","properties":{}})RAW"
    },
    {
        "call_coder",
        "Delegate a Lua script writing or modification task to the CODER agent. CODER reads the active script, implements the changes, and saves the file. Use this whenever the user asks to update, fix, or extend the game code — do NOT just mention @coder in text, call this tool instead.",
        R"RAW({"type":"object","required":["task"],"properties":{"task":{"type":"string","description":"Full description of what CODER should implement or modify. Include the spec, rule changes, and any constraints."}}})RAW"
    },
    {
        "start_interview",
        "Launch a structured design interview: the system will ask the designer a series of targeted questions one at a time, then synthesize the answers into a design brief. Use this when the user has a vague idea and needs help articulating it, or when you need structured information to proceed. Topics: 'concept' (general game discovery), 'mechanic' (deep-dive on a specific mechanic), 'balance' (desired balance properties), 'feeling' (target player experience).",
        R"RAW({"type":"object","properties":{"topic":{"type":"string","description":"Interview topic: concept | mechanic | balance | feeling. Default: concept"},"context":{"type":"string","description":"Optional: what you already know, to avoid redundant questions"}}})RAW"
    },
    {
        "start_design_pipeline",
        "Start (or resume) the guided end-to-end design pipeline: concept → mechanics → prototype → simulate → analyze → rulebook. Each phase runs sequentially with user confirmation between phases. Use when the user wants to design and test a NEW game from scratch with a structured flow (equivalent to the /design command). Do not use for single questions or small changes.",
        R"RAW({"type":"object","properties":{}})RAW"
    },
    {
        "write_rulebook",
        "Generate the complete player-facing rulebook (Markdown) for the active game script and save it as <game>_rules.md in the project folder. The Lua implementation is the source of truth; the design document (if a /design pipeline ran) adds intent and flavor. Opens the result in the document panel. Use whenever the user asks to write, update, or export the game rules (regolamento).",
        R"RAW({"type":"object","properties":{}})RAW"
    },
    {
        "list_scripts",
        "List all available game scripts in the scripts directory. Call this if you're unsure which script filename to use.",
        R"RAW({"type":"object","properties":{}})RAW"
    },
    {
        "list_ai_profiles",
        "List all configured AI profiles available as game players.",
        R"RAW({"type":"object","properties":{}})RAW"
    },
    {
        "add_ai_profile",
        "Add a new named AI profile. Ask the user for name, provider, and model if not specified.",
        R"RAW({
  "type": "object",
  "required": ["name","provider","model"],
  "properties": {
    "name":     { "type": "string", "description": "Short user-facing name, e.g. 'gemini', 'gpt4o', 'llama-local'" },
    "provider": { "type": "string", "description": "One of: ollama, openrouter, claude, gemini, openai" },
    "model":    { "type": "string", "description": "Full model string, e.g. 'google/gemini-flash-2.0' or 'claude-haiku-4-5-20251001'" },
    "url":      { "type": "string", "description": "Optional custom endpoint (e.g. remote Ollama URL)" }
  }
})RAW"
    },
    {
        "del_ai_profile",
        "Remove a named AI profile by name.",
        R"RAW({"type":"object","required":["name"],"properties":{"name":{"type":"string"}}})RAW"
    },
    {
        "launch_sim",
        "Launch a board game simulation. Use profile names (from list_ai_profiles) for AI players.",
        R"RAW({
  "type": "object",
  "required": ["script"],
  "properties": {
    "script": {
      "type": "string",
      "description": "Game script filename or game name. e.g. azul_logic.lua or azul."
    },
    "num_games": {
      "type": "integer",
      "description": "Number of games. 1 for human play, 10-100 for AI balance testing."
    },
    "players": {
      "type": "array",
      "description": "Player list. Each player is human or an AI profile name.",
      "items": {
        "type": "object",
        "required": ["id","profile"],
        "properties": {
          "id":      { "type": "string", "description": "Slot: p1, p2, p3..." },
          "profile": { "type": "string", "description": "Profile name from list_ai_profiles, or 'human'" }
        }
      }
    }
  }
})RAW"
    },
    TOOL_WEB_SEARCH,
    // ── Game session tools ────────────────────────────────────────────────────
    {"load_game",
     "Load a game script into the interactive game session. Resets any current game state.",
     R"({"type":"object","required":["script"],"properties":{"script":{"type":"string","description":"Script filename, e.g. azul_logic.lua"}}})"},
    {"game_state",
     "Read the current game state as a JSON snapshot. Use to understand the board before commenting or modifying.",
     R"({"type":"object","properties":{}})"},
    {"game_display",
     "Show the current game board panel(s) in the terminal. Call to refresh visual output.",
     R"({"type":"object","properties":{}})"},
    {"game_next_turn",
     "Advance the active game by one AI turn. Returns what the player did.",
     R"({"type":"object","properties":{}})"},
    {"human_move",
     "Submit a human move in the active game session. The move string must match the game's input format (shown in game_state under 'move_format'). After a valid human move, AI turns auto-advance until it is the human's turn again.",
     R"({"type":"object","required":["move"],"properties":{"move":{"type":"string","description":"Move in the game's required format, e.g. '3 B 2' (source color row) for Azul"}}})"},
    {"eval_lua",
     "Execute Lua code in the LIVE game state (g_game). Requires user approval. Use for on-the-fly rule changes, state inspection, or bug testing. For safe prototyping without affecting the game use sandbox_eval instead.",
     R"({"type":"object","required":["code"],"properties":{"code":{"type":"string","description":"Lua code to execute in the game state"}}})"},
    {"sandbox_eval",
     "Execute Lua code in the isolated sandbox (no effect on the live game). Use for prototyping new scripts, testing functions, or analyzing JSONL data.",
     R"({"type":"object","required":["code"],"properties":{"code":{"type":"string","description":"Lua code to execute in the sandbox"}}})"},
    {"game_save",
     "Save the current game state snapshot to a file so it can be resumed later.",
     R"({"type":"object","properties":{"filename":{"type":"string","description":"Optional filename. Defaults to auto-generated name."}}})"},
    {"game_quit",
     "End the current interactive game session and reset the game state.",
     R"({"type":"object","properties":{}})"},
    {"read_system_prompt",
     "Read the current get_system_prompt() content from the active Lua script. Use before editing so you know what's already there.",
     R"({"type":"object","properties":{}})"},
    {"update_system_prompt",
     "Replace the get_system_prompt() body in the active Lua script with new text. The prompt is the strategy guide shown to AI players each turn. No approval needed — this is text, not code. If a game is running the new prompt takes effect immediately.",
     R"({"type":"object","required":["prompt"],"properties":{"prompt":{"type":"string","description":"The new strategy prompt text. Plain text — do not wrap in Lua return/quotes, those are added automatically."}}})"},
    {"sim_status",
     "Check the status of the background batch simulation (AI vs AI).",
     R"({"type":"object","properties":{}})"},
    {"toggle_display_mode",
     "Toggle game display between raw Lua output (default, consistent) and LLM-rendered output (prettier but may vary). Returns the new mode.",
     R"({"type":"object","properties":{}})"},
    {"analyze_session",
     "Run statistical and qualitative analysis on one or more simulation session JSONL files. Invokes BALANCE (win rates, retry rates, error types, intent rates) and PLAYTESTER (game flow, decision quality, catch-up). Use after a simulation completes. If no file is specified, analyzes the most recent session.",
     R"({"type":"object","properties":{"files":{"type":"array","items":{"type":"string"},"description":"List of JSONL session file paths. Bare filenames (no path) are looked up in the sessions/ directory. Supports glob patterns like sessions/azul_*.jsonl. If empty, uses the most recent session."}}})"},
    };
}

// Infer provider from model name when the LLM leaves provider as "ollama" but sets a cloud model.
static AIProvider infer_provider(const std::string& model, AIProvider current) {
    if (model.empty()) return current;
    std::string lo = model;
    std::transform(lo.begin(), lo.end(), lo.begin(), ::tolower);
    if (lo.find("gemini")    != std::string::npos) return AIProvider::GEMINI;
    if (lo.find("claude")    != std::string::npos ||
        lo.find("anthropic") != std::string::npos) return AIProvider::CLAUDE;
    if (lo.find("gpt")       != std::string::npos ||
        lo.find("openai")    != std::string::npos) return AIProvider::OPENAI;
    if (lo.find('/')         != std::string::npos) return AIProvider::OPENROUTER;
    return current;
}

// Forward declarations — defined later in file
void run_analyze(const std::vector<std::string>& files_raw, std::vector<Message>& design_hist);
void run_interview(const std::string& topic, std::vector<Message>& design_hist);
static std::string generate_rulebook(std::vector<Message>& design_hist);
void save_design_history(const std::vector<Message>& h);
bool add_designer_note(const std::string& note);
std::string designer_profile_block();
static std::string read_file_text(const std::string& path, size_t max_bytes = 500000);
static std::string try_pdftotext(const std::string& path);
static std::string try_docx(const std::string& path);
static std::string try_pptx(const std::string& path);
static std::string try_xlsx(const std::string& path);

static std::string orchestrator_execute(const std::string& tool_name,
                                        const std::string& args_json) {
    dlog("tool_call", tool_name + " args=" + args_json.substr(0, 200));
    if (tool_name == "ask_clarification") {
        try {
            json j = json::parse(args_json);
            std::string q = j.value("question", "");
            if (q.empty()) return "Error: empty question";
            nc_out("[?] " + q + "\n");
            std::string answer;
            if (g_web_mode) answer = g_web.wait_input(q);
            else            std::getline(std::cin, answer);
            return answer.empty() ? "(no answer)" : answer;
        } catch (const std::exception& e) {
            return std::string("Error: ") + e.what();
        }
    }

    if (tool_name == "read_document") {
        try {
            json j; try { j = json::parse(args_json); } catch (...) {}
            std::string filename = j.value("filename", "");
            // Security: no absolute paths, no traversal
            if (filename.empty() || filename[0] == '/' || filename.find("..") != std::string::npos)
                return json{{"error", "invalid path"}}.dump();
            // Whitelist extensions
            std::string ext = fs::path(filename).extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
            static const std::vector<std::string> allowed = {
                ".txt", ".md", ".lua", ".json", ".pdf", ".docx", ".pptx", ".xlsx"
            };
            if (std::find(allowed.begin(), allowed.end(), ext) == allowed.end())
                return json{{"error", "unsupported file type: " + ext}}.dump();
            if (!fs::exists(filename))
                return json{{"error", "file not found: " + filename}}.dump();

            std::string content;
            if (ext == ".docx")       content = try_docx(filename);
            else if (ext == ".pptx")  content = try_pptx(filename);
            else if (ext == ".xlsx")  content = try_xlsx(filename);
            else if (ext == ".pdf")   content = try_pdftotext(filename);
            else                      content = read_file_text(filename);

            if (content.empty())
                return json{{"error", "could not read file (is unzip/pdftotext installed?)"}}.dump();

            // Truncate if huge
            static const size_t MAX_DOC = 60000;
            bool truncated = false;
            if (content.size() > MAX_DOC) { content = content.substr(0, MAX_DOC); truncated = true; }

            nc_out(C::GRY + "[TOOL] read_document(" + filename + ") → "
                   + std::to_string(content.size()) + " bytes"
                   + (truncated ? " (truncated)" : "") + C::R + "\n");

            return json{{"ok", true}, {"filename", filename}, {"content", content},
                        {"truncated", truncated}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "write_project_file") {
        try {
            json j = json::parse(args_json);
            std::string filename = j.value("filename", "");
            std::string content  = j.value("content", "");
            if (filename.empty()) return json{{"error","filename required"}}.dump();
            if (filename.find("..") != std::string::npos || filename[0] == '/')
                return json{{"error","invalid path"}}.dump();
            // Only .md and .txt allowed
            auto ext4 = filename.size() >= 4 ? filename.substr(filename.size()-4) : "";
            auto ext3 = filename.size() >= 3 ? filename.substr(filename.size()-3) : "";
            if (ext3 != ".md" && ext4 != ".txt")
                return json{{"error","only .md and .txt files allowed — use @coder for .lua"}}.dump();
            // Approval
            std::string label = "Write " + filename + " (" + std::to_string(content.size()) + " bytes)";
            if (!g_web.wait_approval(label))
                return json{{"error","user rejected write_project_file"}}.dump();
            // Create parent dir if needed
            auto parent = fs::path(filename).parent_path();
            if (!parent.empty()) fs::create_directories(parent);
            std::ofstream f(filename);
            if (!f) return json{{"error","failed to open " + filename}}.dump();
            f << content;
            f.close();
            nc_out(C::GRN + "[TOOL] write_project_file → " + filename + C::R + "\n");
            return json{{"ok", true}, {"filename", filename}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "view_document") {
        try {
            json j = json::parse(args_json);
            std::string filename = j.value("filename", "");
            if (filename.empty()) return json{{"error","filename required"}}.dump();
            if (filename.find("..") != std::string::npos || (!filename.empty() && filename[0] == '/'))
                return json{{"error","invalid path"}}.dump();
            if (!g_web_mode) return json{{"error","view_document requires web mode"}}.dump();
            if (!fs::exists(filename))
                return json{{"error","file not found: " + filename}}.dump();
            std::string content = read_file_text(filename);
            if (content.empty()) return json{{"error","empty or unreadable file: " + filename}}.dump();
            auto fname = fs::path(filename).filename().string();
            g_web.set_title(fname);
            g_web.set_board_renderer("(raw) => renderMarkdown(raw)");
            g_web.set_board(content);
            g_web.game_doc_mode = true;
            g_web.game_visible = true;
            g_web.set_doc_path(filename);
            nc_out(C::GRN + "[TOOL] view_document → " + filename + C::R + "\n");
            return json{{"ok", true}, {"filename", filename}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "close_document") {
        if (g_web_mode) {
            g_web.clear_board_renderer();
            g_web.set_board("");
            g_web.game_doc_mode = false;
            g_web.game_visible = false;
            g_web.set_doc_path("");
        }
        return json{{"ok", true}}.dump();
    }

    if (tool_name == "call_coder") {
        try {
            json j = json::parse(args_json);
            std::string task = j.value("task", "");
            if (task.empty()) return json{{"error","task required"}}.dump();
            std::string coder_prompt = build_coder_prompt(task, !g_cfg.active_script.empty());
            std::vector<Message> empty_hist;
            auto& hist = g_design_hist ? *g_design_hist : empty_hist;
            auto th = trim_history(hist, g_cfg.max_history_turns);
            nc_out(C::GRY + agent_tag(Agent::CODER) + " thinking..." + C::R + "\n");
            std::string coder_reply = coder_llm_call(th, coder_prompt);
            // Detect API/LLM error — coder_llm_call returns raw {"error":...} JSON on failure
            bool is_error = false;
            std::string error_msg;
            try {
                json jr = json::parse(coder_reply);
                if (jr.contains("error")) { is_error = true; error_msg = jr["error"]; }
            } catch (...) {}
            if (is_error) {
                nc_err(C::RED + "[CODER] LLM error: " + error_msg + C::R + "\n");
                return json{{"error", "CODER LLM call failed: " + error_msg}}.dump();
            }
            say(Agent::CODER, coder_reply);
            return json{{"ok", true}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "start_interview") {
        try {
            json j; try { j = json::parse(args_json); } catch (...) {}
            std::string topic   = j.value("topic", "concept");
            std::string context = j.value("context", "");
            // Stash topic+context for REPL to pick up after tool loop exits
            g_pending_interview = topic + (context.empty() ? "" : "\n" + context);
            return json{{"ok", true}, {"message",
                "Interview started. Questions will follow — wait for synthesis before proceeding."}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "write_rulebook") {
        std::vector<Message> dummy;
        std::string fname = generate_rulebook(g_design_hist ? *g_design_hist : dummy);
        if (fname.empty())
            return json{{"error", "rulebook generation failed — is there an active script? "
                         "(load_game or /design first)"}}.dump();
        return json{{"ok", true}, {"file", fname},
                    {"message", "Rulebook written and opened in the document panel. "
                     "Tell the user the file name; do not repeat the full rules in chat."}}.dump();
    }

    if (tool_name == "start_design_pipeline") {
        // Deferred like start_interview — the pipeline runs LLM calls and
        // wait_input gates, so it must execute at REPL top level, not inside
        // this tool loop.
        g_pending_design = true;
        std::string phase = g_design_flow.active
            ? std::string(DESIGN_PHASES[g_design_flow.phase]) : std::string("concept");
        return json{{"ok", true}, {"message",
            "Design pipeline will " + std::string(g_design_flow.active ? "resume at" : "start with")
            + " phase '" + phase + "' right after your reply. Tell the user it is starting; do not describe the phases yourself."}}.dump();
    }

    if (tool_name == "update_designer_profile") {
        try {
            json j = json::parse(args_json);
            std::string note = j.value("note", "");
            if (note.empty()) return json{{"error","empty note"}}.dump();
            bool added = add_designer_note(note);
            if (added) {
                nc_out(C::GRY + "[PROFILE] Saved: " + note + C::R + "\n");
                return json{{"ok", true}, {"message", "Profile note saved."}}.dump();
            }
            return json{{"ok", false}, {"message", "Note already present (duplicate)."}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "web_search") {
        try {
            json j = json::parse(args_json);
            return web_search_execute(j.value("query", ""));
        } catch (const std::exception& e) {
            return std::string("Error: ") + e.what();
        }
    }

    if (tool_name == "list_ai_profiles") {
        if (g_cfg.ai_profiles.empty())
            return json{{"profiles", json::array()},
                        {"message", "No profiles configured. Use add_ai_profile to add one."}}.dump();
        json arr = json::array();
        for (auto& p : g_cfg.ai_profiles)
            arr.push_back({{"name",p.name},{"provider",p.provider},{"model",p.model},{"url",p.url}});
        return json{{"profiles", arr}}.dump();
    }

    if (tool_name == "add_ai_profile") {
        try {
            json j = json::parse(args_json);
            AiProfile p;
            p.name     = j.value("name",     "");
            p.provider = j.value("provider", "");
            p.model    = j.value("model",    "");
            p.url      = j.value("url",      "");
            if (p.name.empty() || p.provider.empty() || p.model.empty())
                return json{{"error","name, provider, and model are required"}}.dump();
            // Replace existing profile with same name
            auto it = std::find_if(g_cfg.ai_profiles.begin(), g_cfg.ai_profiles.end(),
                                   [&](const AiProfile& x){ return x.name == p.name; });
            if (it != g_cfg.ai_profiles.end()) *it = p;
            else g_cfg.ai_profiles.push_back(p);
            save_settings();
            nc_out(C::GRN + "  [profile] added: " + p.name + " → " + p.provider + " / " + p.model + C::R + "\n");
            dlog("profile", "add: " + p.name + " " + p.provider + "/" + p.model);
            return json{{"ok",true},{"name",p.name},{"provider",p.provider},{"model",p.model}}.dump();
        } catch (const std::exception& e) { return json{{"error",e.what()}}.dump(); }
    }

    if (tool_name == "del_ai_profile") {
        try {
            json j = json::parse(args_json);
            std::string name = j.value("name","");
            auto it = std::find_if(g_cfg.ai_profiles.begin(), g_cfg.ai_profiles.end(),
                                   [&](const AiProfile& x){ return x.name == name; });
            if (it == g_cfg.ai_profiles.end())
                return json{{"error","profile not found: " + name}}.dump();
            g_cfg.ai_profiles.erase(it);
            save_settings();
            nc_out(C::GRY + "  [profile] removed: " + name + C::R + "\n");
            return json{{"ok",true}}.dump();
        } catch (const std::exception& e) { return json{{"error",e.what()}}.dump(); }
    }

    // ── Game session tools ────────────────────────────────────────────────────

    if (tool_name == "load_game") {
        try {
            json j = json::parse(args_json);
            std::string script = j.value("script", "");
            if (script.empty()) return json{{"error","script required"}}.dump();
            if (script.size() < 4 || script.substr(script.size()-4) != ".lua")
                script = find_script_for_game(script);
            if (script.empty()) return json{{"error","script not found"}}.dump();
            std::string err = game_load_script(script);
            if (!err.empty()) return json{{"error", err}}.dump();
            nc_out(C::GRY + "  [game] loaded " + script + C::R + "\n");
            g_cfg.active_script = script;
            return json{{"ok", true}, {"script", script},
                        {"compat_mode", g_game.compat_mode}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "game_state") {
        if (!g_game.active) return json{{"error","no active game"}}.dump();
        std::string disp = g_game.display_state();
        // Active player info
        std::string active_id, active_type;
        try {
            sol::protected_function gap = g_game.lua["get_active_player"];
            if (gap.valid()) {
                auto r = gap();
                if (r.valid()) {
                    sol::table t = r;
                    active_id   = t.get_or<std::string>("id",   "");
                    active_type = t.get_or<std::string>("type", "");
                }
            }
        } catch (...) {}
        // Move format hint from game system prompt (first 200 chars)
        std::string move_fmt;
        try { move_fmt = g_game.lua["get_system_prompt"]().get<std::string>().substr(0, 200); } catch (...) {}
        return json{{"ok", true}, {"turn", g_game.turn_num},
                    {"game_over", g_game.game_over},
                    {"active_player_id", active_id},
                    {"active_player_type", active_type},
                    {"move_format_hint", move_fmt},
                    {"display", disp}}.dump();
    }

    if (tool_name == "game_display") {
        if (g_cfg.llm_render_game)
            game_llm_render_display();
        else
            game_show_display();
        return json{{"ok", true}}.dump();
    }

    if (tool_name == "game_next_turn") {
        if (!g_game.active) return json{{"error","no active game — call load_game first"}}.dump();
        if (g_game.game_over) return json{{"info","game already over"}}.dump();

        std::string result = game_advance_turn_direct();
        game_show_display();
        return json{{"ok", true}, {"result", result},
                    {"turn", g_game.turn_num},
                    {"game_over", g_game.game_over}}.dump();
    }

    if (tool_name == "human_move") {
        if (!g_game.active)    return json{{"error","no active game"}}.dump();
        if (g_game.game_over)  return json{{"info","game already over"}}.dump();
        try {
            json j = json::parse(args_json);
            std::string move = j.value("move", "");
            if (move.empty()) return json{{"error","move required"}}.dump();

            // Check it's the human's turn
            std::string pid, ptype;
            try {
                sol::protected_function gap = g_game.lua["get_active_player"];
                if (gap.valid()) {
                    auto r = gap();
                    if (r.valid()) {
                        sol::table t = r;
                        pid   = t.get_or<std::string>("id",   "");
                        ptype = t.get_or<std::string>("type", "AI");
                    }
                }
            } catch (...) {}
            bool is_human = (ptype == "HUMAN");
            for (auto& slot : g_game.players)
                if (slot.id == pid && slot.is_human) { is_human = true; break; }
            if (!is_human)
                return json{{"error","not the human's turn — call game_next_turn to advance AI"}}.dump();

            // Apply the move — snapshot first so an invalid move can't leave
            // state half-mutated (mirrors the terminal human loop).
            std::string saved_snap = g_game.snapshot();
            bool move_ok = false;
            std::string move_err;
            bool move_end = false;
            try {
                sol::protected_function phm = g_game.lua["process_human_move"];
                auto pr = phm(move);
                if (pr.valid()) {
                    sol::table r = pr;
                    move_ok  = r["success"].get_or(false);
                    move_end = r["end_game"].get_or(false);
                    if (!move_ok) move_err = r["error"].get_or(std::string("invalid move"));
                } else {
                    sol::error se = pr; move_err = se.what();
                }
            } catch (const std::exception& e) { move_err = e.what(); }

            if (!move_ok) {
                if (!saved_snap.empty()) {
                    try { g_game.lua["restore_state"](saved_snap); } catch (...) {}
                }
                return json{{"error", move_err}}.dump();
            }

            g_game.game_over = move_end;
            g_game.turn_num++;
            std::string snap;
            try { snap = g_game.lua["get_state_snapshot"]().get<std::string>(); } catch (...) {}
            append_turn_to_jsonl(g_game.session_file, pid, "HUMAN", "human", "human",
                                  move, move, "", true, 0, {}, snap);
            g_game.hist.push_back({"system", "Human " + pid + " played: " + move, pid});
            game_show_display();

            // Auto-advance AI turns
            std::string ai_results;
            int ai_safety = 0;
            while (!g_game.game_over && ai_safety < 50) {
                ai_safety++;
                std::string npid, nptype;
                try {
                    auto r = g_game.lua["get_active_player"]();
                    if (r.valid()) {
                        sol::table t = r;
                        npid   = t.get_or<std::string>("id",   "");
                        nptype = t.get_or<std::string>("type", "AI");
                    }
                } catch (...) { break; }
                bool np_human = (nptype == "HUMAN");
                for (auto& slot : g_game.players)
                    if (slot.id == npid && slot.is_human) { np_human = true; break; }
                if (np_human) break;
                std::string ai_res = game_advance_turn_direct();
                ai_results += ai_res + "; ";
                game_show_display();
            }
            if (ai_safety >= 50) {
                g_game.game_over = true;
                std::string smsg = "Safety limit: 50 AI turns without human input — game aborted";
                nc_err(C::YLW + smsg + C::R + "\n");
                if (g_web_mode) g_web.push_chat("⚠ " + smsg, true, "system");
                ai_results += smsg;
            }

            return json{{"ok", true}, {"turn", g_game.turn_num},
                        {"game_over", g_game.game_over},
                        {"ai_turns", ai_results.empty() ? "none" : ai_results}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "eval_lua") {
        if (!g_game.active) return json{{"error","no active game"}}.dump();
        try {
            json j = json::parse(args_json);
            std::string code = j.value("code", "");
            if (code.empty()) return json{{"error","code required"}}.dump();
            nc_out("\n[EVAL_LUA] Approve before execution:\n" + code + "\n");
            bool approved = false;
            if (g_web_mode) {
                approved = g_web.wait_approval("Execute Lua code?\n\n" + code);
            } else {
                std::string ans;
                std::cout << "  → Approve? [y/N] " << std::flush;
                std::getline(std::cin, ans);
                approved = (!ans.empty() && (ans[0] == 'y' || ans[0] == 'Y'));
            }
            if (!approved) return json{{"error","user denied"}}.dump();
            auto [ok, out] = g_game.exec(code);
            nc_out(C::GRY + "  [eval] " + (ok ? "ok" : "error") + "\n" + C::R);
            return json{{"ok", ok}, {"output", out}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "sandbox_eval") {
        try {
            json j = json::parse(args_json);
            std::string code = j.value("code", "");
            if (code.empty()) return json{{"error","code required"}}.dump();
            auto [ok, out] = g_sandbox.exec(code);
            nc_out(C::GRY + "  [sandbox] " + (ok ? std::string("ok") : std::string("error")) + "\n" + C::R);
            return json{{"ok", ok}, {"output", out}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "game_save") {
        if (!g_game.active) return json{{"error","no active game"}}.dump();
        try {
            json j;
            try { j = json::parse(args_json); } catch (...) {}
            std::string fname = j.value("filename", "");
            if (fname.empty()) {
                auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                std::ostringstream ts;
                ts << std::put_time(std::localtime(&t), "%Y%m%d_%H%M%S");
                std::string base = g_game.script_name.substr(0, g_game.script_name.size()-4);
                fname = g_cfg.sessions_path + base + "_save_" + ts.str() + ".json";
            }
            std::string snap = g_game.snapshot();
            std::ofstream f(fname);
            if (!f.is_open()) return json{{"error","cannot open "+fname}}.dump();
            json sv{{"script", g_game.script_name}, {"turn", g_game.turn_num},
                    {"snapshot", snap}};
            f << sv.dump(2);
            return json{{"ok", true}, {"file", fname}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "game_quit") {
        g_game.reset();
        g_cfg.llm_render_game = false;
        if (g_web_mode) g_web.clear_board_renderer();
        g_web.game_doc_mode = false;
        g_web.game_visible = false;
        nc_out("  [game] session ended.\n");
        return json{{"ok", true}}.dump();
    }

    if (tool_name == "read_system_prompt") {
        if (g_cfg.active_script.empty())
            return json{{"error","no active script"}}.dump();
        std::string path = g_cfg.scripts_path + g_cfg.active_script;
        std::ifstream f(path);
        if (!f) return json{{"error","cannot read " + path}}.dump();
        std::string src((std::istreambuf_iterator<char>(f)), {});
        auto fpos = src.find("function get_system_prompt()");
        if (fpos == std::string::npos)
            return json{{"error","get_system_prompt not found in script"}}.dump();
        // Fast extraction: detect return format and pull content directly.
        // Handles [=*[...]=*], [[...]], and "..." without needing a full Lua parser.
        std::string result;
        // [=*[ pattern
        static auto find_long_str = [](const std::string& s, size_t from) -> std::pair<std::string,size_t> {
            for (size_t p = from; p < s.size(); ) {
                if (s[p] != '[') { p++; continue; }
                size_t eq = 0; size_t q = p+1;
                while (q < s.size() && s[q]=='=') { eq++; q++; }
                if (q < s.size() && s[q]=='[') {
                    // Found opening [=*[
                    size_t content_start = q+1;
                    // Skip immediate newline
                    if (content_start < s.size() && s[content_start]=='\n') content_start++;
                    // Find matching ]=*]
                    std::string close = "]" + std::string(eq,'=') + "]";
                    auto cp = s.find(close, content_start);
                    if (cp == std::string::npos) return {"", 0};
                    // Trim trailing newline before close
                    size_t end = cp;
                    if (end > 0 && s[end-1]=='\n') end--;
                    return {s.substr(content_start, end - content_start), cp + close.size()};
                }
                p = q;
            }
            return {"", 0};
        };
        auto [ls, ls_end] = find_long_str(src, fpos);
        if (ls_end > 0) {
            result = ls;
        } else {
            // Try "..." single-line
            auto ret = src.find("return ", fpos);
            if (ret != std::string::npos && ret < fpos + 300) {
                auto qs = src.find('"', ret);
                auto qe = src.find('"', qs+1);
                if (qs != std::string::npos && qe != std::string::npos)
                    result = src.substr(qs+1, qe-qs-1);
            }
        }
        if (result.empty()) result = "(empty or unrecognized format)";
        return json{{"ok",true},{"prompt",result},{"script",g_cfg.active_script}}.dump();
    }

    if (tool_name == "update_system_prompt") {
        json j; try { j = json::parse(args_json); } catch(...) {}
        std::string new_prompt = j.value("prompt", "");
        if (new_prompt.empty()) return json{{"error","prompt is required"}}.dump();
        if (g_cfg.active_script.empty())
            return json{{"error","no active script"}}.dump();
        std::string path = g_cfg.scripts_path + g_cfg.active_script;
        std::ifstream f(path);
        if (!f) return json{{"error","cannot read "+path}}.dump();
        std::string src((std::istreambuf_iterator<char>(f)), {});
        auto pos = src.find("function get_system_prompt()");
        if (pos == std::string::npos)
            return json{{"error","get_system_prompt not found"}}.dump();
        // Find matching 'end' with the shared Lua block scanner
        size_t i = lua_function_end(src, pos);
        if (i == std::string::npos) return json{{"error","malformed get_system_prompt — end not found"}}.dump();
        std::string repl = "function get_system_prompt()\n    return [=[\n" + new_prompt + "\n]=]\nend";
        std::string new_src = src.substr(0, pos) + repl + src.substr(i);
        std::ofstream out(path);
        if (!out) return json{{"error","cannot write "+path}}.dump();
        out << new_src; out.close();
        if (g_game.active) {
            try { g_game.lua.script("function get_system_prompt() return [=[\n" + new_prompt + "\n]=] end"); }
            catch (...) {}
        }
        dlog("TOOL", "update_system_prompt → " + g_cfg.active_script);
        return json{{"ok",true},{"script",g_cfg.active_script},{"chars",(int)new_prompt.size()}}.dump();
    }

    if (tool_name == "sim_status") {
        return json{{"status", g_sim.status()},
                    {"running", g_sim.is_running()},
                    {"games_done", g_sim.games_done.load()},
                    {"games_total", g_sim.games_total.load()}}.dump();
    }

    if (tool_name == "analyze_session") {
        try {
            json j; try { j = json::parse(args_json); } catch (...) {}
            std::vector<std::string> file_args;
            if (j.contains("files") && j["files"].is_array()) {
                for (auto& f : j["files"]) {
                    std::string p = f.get<std::string>();
                    if (p[0] != '/' && p.find('/') == std::string::npos)
                        p = g_cfg.sessions_path + p;
                    file_args.push_back(p);
                }
            }
            if (file_args.empty() && !g_last_session_file.empty())
                file_args.push_back(g_last_session_file);
            if (file_args.empty())
                return json{{"error","no session file available — run a simulation first"}}.dump();
            std::vector<Message> dummy;
            run_analyze(file_args, g_design_hist ? *g_design_hist : dummy);
            return json{{"ok", true}, {"message","Analysis complete. BALANCE and PLAYTESTER responses shown in chat."}}.dump();
        } catch (const std::exception& e) { return json{{"error", e.what()}}.dump(); }
    }

    if (tool_name == "toggle_display_mode") {
        g_cfg.llm_render_game = !g_cfg.llm_render_game;
        std::string mode = g_cfg.llm_render_game ? "LLM-rendered" : "raw Lua output";
        return json{{"mode", mode}, {"llm_render", g_cfg.llm_render_game}}.dump();
    }

    if (tool_name != "launch_sim") return "Unknown tool: " + tool_name;
    try {
        json j = json::parse(args_json);

        // Resolve script
        std::string script = j.value("script", "");
        if (script.empty()) script = g_cfg.active_script;
        if (script.empty()) return "Error: no script. Ask which game the user wants.";
        if (script.size() < 4 || script.substr(script.size()-4) != ".lua")
            script = find_script_for_game(script);
        if (script.empty()) return "Error: script not found. Use ask_clarification to ask which game.";

        SimConfig cfg;
        cfg.script    = script;
        cfg.num_games = j.value("num_games", 1);

        // Build players — each entry must have a "profile" key (or "human")
        if (j.contains("players") && j["players"].is_array() && !j["players"].empty()) {
            int idx = 1;
            for (auto& p : j["players"]) {
                PlayerCfg pc;
                pc.id = p.value("id", "p" + std::to_string(idx++));
                std::string profile = p.value("profile", "");
                if (profile.empty()) profile = p.value("type", ""); // fallback for old schema

                if (profile == "human") {
                    pc.is_human = true;
                } else if (profile.empty()) {
                    return json{{"error","player " + pc.id + " missing 'profile' field. "
                                 "Use list_ai_profiles to see options."}}.dump();
                } else {
                    std::string err = resolve_profile_to_player(profile, pc);
                    if (!err.empty()) return json{{"error", err}}.dump();
                }
                dlog("launch_sim", "player " + pc.id + " profile=" + profile
                     + (pc.is_human ? " [human]"
                        : " " + provider_to_str(pc.provider) + "/" + pc.model));
                cfg.players.push_back(pc);
            }
        } else {
            // No players specified — ask for clarification
            return json{{"error","No players specified. Use list_ai_profiles to see available AIs, "
                         "then call launch_sim with explicit players array."}}.dump();
        }

        g_cfg.active_script = cfg.script;

        {
            std::string s = C::GRY + "  → launch_sim " + cfg.script + " ×" + std::to_string(cfg.num_games);
            for (auto& pc : cfg.players)
                s += "  " + pc.id + ":" + (pc.is_human ? "human"
                     : provider_to_str(pc.provider) + "/" + pc.model);
            s += C::R + "\n";
            nc_out(s);
        }

        bool has_human = std::any_of(cfg.players.begin(), cfg.players.end(),
                                     [](const PlayerCfg& p){ return p.is_human; });

        if (has_human || cfg.num_games == 1) {
            // Interactive: run synchronously so game state is available for this tool call reply.
            // Reset display mode — renderer is game-specific, must be regenerated for new game.
            g_cfg.llm_render_game = false;
            if (g_web_mode) g_web.clear_board_renderer();
            run_simulation(cfg);
            return "Game loaded and ready. " +
                   std::string(g_game.active ? "Use game_state to read the board. " : "") +
                   "IMPORTANT: Do NOT fabricate the board state from memory. "
                   "Call game_state now to see the real board, then tell the user to play via the game panel.";
        }

        // Batch mode (AI only, N>1): defer to REPL top-level for background thread
        g_pending_sim = cfg;
        return "Batch simulation queued. Running in background. Use sim_status to check progress.";
    } catch (const std::exception& e) {
        return std::string("Error: ") + e.what();
    }
}

// Build the dynamic AI profiles section injected into every ORCHESTRATOR call.
static std::string available_scripts_note() {
    std::string s = "\nAvailable scripts (in " + g_cfg.scripts_path + "):\n";
    auto scripts = list_scripts();
    if (scripts.empty()) {
        s += "  (none found — check scripts_path setting)\n";
    } else {
        for (auto& f : scripts) s += "  " + f + "\n";
    }
    s += "Use the exact filename in launch_sim / load_game. Call list_scripts to refresh.\n";
    return s;
}

static std::string available_profiles_note() {
    std::string s = "\nAvailable AI profiles for game players:\n";
    if (g_cfg.ai_profiles.empty()) {
        s += "  (none — add with: /profile add <name> <provider> <model>)\n";
        s += "  Or ask: 'add gemini as openrouter / google/gemini-2.0-flash-exp'\n";
    } else {
        for (auto& p : g_cfg.ai_profiles) {
            s += "  " + p.name + "  →  " + p.provider + " / " + p.model;
            if (!p.url.empty()) s += "  (url: " + p.url + ")";
            s += "\n";
        }
    }
    s += "\nUse only these profile names in launch_sim. \"human\" is always valid.\n";
    s += "If the user asks for an AI not in this list, use add_ai_profile first, then launch_sim.\n";
    return s;
}

// Inject active game context so the orchestrator knows not to start a new game.
static std::string active_game_note() {
    if (!g_game.active) return "";
    std::string s = "\n\n=== ACTIVE GAME SESSION ===\n";
    s += "Script: " + g_game.script_name + "  |  Turn: " + std::to_string(g_game.turn_num);
    if (g_game.game_over) s += "  |  GAME OVER";
    s += "\n";
    s += "The user is CURRENTLY PLAYING this game in the right panel.\n";
    s += "IMPORTANT RULES:\n";
    s += "  - Do NOT call launch_sim unless the user explicitly says they want a NEW game.\n";
    s += "  - Words like 'la partita', 'azul', 'mossa', 'move', 'what should I do' refer to THIS game.\n";
    s += "  - To answer move/strategy questions, call game_state first.\n";
    s += "  - To EXECUTE a human move (when the user tells you what to play), call human_move.\n";
    s += "    DO NOT use eval_lua for moves — eval_lua is for Lua code debugging only.\n";
    s += "    The move format is shown in game_state under 'move_format_hint'.\n";
    s += "  - After human_move succeeds, AI turns auto-advance — no need to call game_next_turn.\n";
    s += "=== END ACTIVE GAME ===\n";
    return s;
}

static std::string orchestrator_llm_call(const std::vector<Message>& history,
                                          const std::string& prompt) {
    auto tools = make_orchestrator_tools();
    std::string sys = PROMPT_ORCHESTRATOR_BASE + available_scripts_note() + available_profiles_note() + active_game_note() + designer_profile_block();

    dlog("llm_call", "provider=" + provider_to_str(g_cfg.design_provider)
                   + " model=" + g_cfg.design_model
                   + " prompt=" + prompt.substr(0, 500));

    auto exec  = [](const std::string& n, const std::string& a) {
        return orchestrator_execute(n, a);
    };

    std::string reply;
    switch (g_cfg.design_provider) {
        case AIProvider::CLAUDE:
            reply = claude_tool_loop(sys, history, prompt,
                                     claude_model, tools, exec);
            break;
        case AIProvider::OPENAI:
            reply = openai_tool_loop(openai_baseUrl, openai_api_key,
                                     openai_model, sys,
                                     history, prompt, tools, exec);
            break;
        case AIProvider::OPENROUTER:
            reply = openai_tool_loop(openrouter_baseUrl, openrouter_api_key,
                                     g_cfg.design_model, sys,
                                     history, prompt, tools, exec);
            break;
        default: {
            // Ollama/Gemini: no native tool calling.
            // Instruct the LLM to emit a LAUNCH_SIM: line; we parse and execute it here.
            std::string no_tool_sys = sys + R"(
IMPORTANT — tool calls are NOT available in this session.
When the user wants to start a game simulation, output this EXACT format on its own line at the end:
LAUNCH_SIM:{"script":"<script>","num_games":<n>,"players":[{"id":"p1","profile":"<profile-name-or-human>"},{"id":"p2","profile":"<profile-name-or-human>"}]}
"profile" must be one of the AI profile names listed above, or "human" for a human player.
Replace placeholders with real values. Do not wrap in markdown. Output nothing after that line.
If you have no need to launch a sim, do NOT output the LAUNCH_SIM line.)";

            std::string resp = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                        no_tool_sys, history, prompt);

            // Parse and execute LAUNCH_SIM: if present
            const std::string marker = "LAUNCH_SIM:";
            auto pos = resp.find(marker);
            if (pos != std::string::npos) {
                std::string args = resp.substr(pos + marker.size());
                auto nl = args.find('\n');
                if (nl != std::string::npos) args = args.substr(0, nl);
                // Trim whitespace
                while (!args.empty() && (args.front() == ' ' || args.front() == '\t')) args.erase(args.begin());
                while (!args.empty() && (args.back()  == ' ' || args.back()  == '\r')) args.pop_back();

                orchestrator_execute("launch_sim", args);

                // Remove the LAUNCH_SIM line from displayed reply
                resp = resp.substr(0, pos);
                while (!resp.empty() && (resp.back() == '\n' || resp.back() == ' ')) resp.pop_back();
            }
            reply = resp;
            break;
        }
    }
    dlog("llm_resp", "provider=" + provider_to_str(g_cfg.design_provider)
                   + " reply=" + reply.substr(0, 500));
    return reply;
}

// ─── /init ───────────────────────────────────────────────────────────────────

static std::string read_file_text(const std::string& path, size_t max_bytes) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return "";
    auto sz = f.tellg();
    if (sz <= 0) return "";
    f.seekg(0);
    size_t to_read = std::min((size_t)sz, max_bytes);
    std::string s(to_read, '\0');
    f.read(&s[0], to_read);
    return s;
}

static std::string try_pdftotext(const std::string& path) {
    std::string tmp = "/tmp/meeple_pdf_" + std::to_string(std::hash<std::string>{}(path)) + ".txt";
    // sh_quote: path can be LLM-supplied (read_document) — double quotes alone
    // still allow $(...) injection.
    std::string cmd = "pdftotext " + sh_quote(path) + " " + sh_quote(tmp) + " 2>/dev/null < /dev/null";
    if (system(cmd.c_str()) == 0) return read_file_text(tmp);
    return "";
}

// Strip XML/HTML tags, collapse whitespace — for docx/pptx XML extraction
static std::string strip_xml_tags(const std::string& xml) {
    std::string out;
    out.reserve(xml.size() / 2);
    bool in_tag = false;
    for (char c : xml) {
        if      (c == '<') { in_tag = true; if (!out.empty() && out.back() != ' ') out += ' '; }
        else if (c == '>') { in_tag = false; }
        else if (!in_tag) {
            if (c == '\t' || c == '\r') c = ' ';
            if (c == ' ' && (!out.empty() && out.back() == ' ')) continue;
            out += c;
        }
    }
    // Trim trailing space
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}


// ─── Native ZIP reader (no subprocess) ──────────────────────────────────────
// Reads a single entry from a ZIP archive using zlib for DEFLATE decompression.
// Returns empty string on any error. Works for xlsx/docx/pptx (all ZIP-based).

static std::string zip_read_entry(const std::string& zip_path, const std::string& entry_name) {
    std::ifstream f(zip_path, std::ios::binary);
    if (!f) return "";

    // Locate End of Central Directory (EOCD) record: PK\x05\x06
    f.seekg(0, std::ios::end);
    std::streamsize file_size = f.tellg();
    if (file_size < 22) return "";

    // EOCD is in the last 22+comment_len bytes; ZIP comment max = 65535
    std::streamsize search_start = std::max(std::streamsize(0), file_size - 65557);
    f.seekg(search_start);
    std::string tail(file_size - search_start, '\0');
    f.read(&tail[0], tail.size());

    int eocd_pos = -1;
    for (int i = (int)tail.size() - 22; i >= 0; --i) {
        if ((uint8_t)tail[i]==0x50 && (uint8_t)tail[i+1]==0x4b &&
            (uint8_t)tail[i+2]==0x05 && (uint8_t)tail[i+3]==0x06) {
            eocd_pos = i; break;
        }
    }
    if (eocd_pos < 0) return "";

    auto u16 = [](const char* b) -> uint16_t {
        return (uint8_t)b[0] | ((uint8_t)b[1] << 8);
    };
    auto u32 = [](const char* b) -> uint32_t {
        return (uint8_t)b[0] | ((uint8_t)b[1] << 8) |
               ((uint8_t)b[2] << 16) | ((uint8_t)b[3] << 24);
    };

    uint32_t cd_offset = u32(&tail[eocd_pos + 16]);
    uint16_t cd_count  = u16(&tail[eocd_pos + 8]);

    // Walk central directory
    f.clear();
    f.seekg(cd_offset);
    for (int i = 0; i < cd_count; ++i) {
        char sig[4]; f.read(sig, 4);
        if (sig[0]!='P'||sig[1]!='K'||sig[2]!=1||sig[3]!=2) break;

        char hdr[42]; f.read(hdr, 42);
        uint16_t method    = u16(hdr + 6);
        uint32_t comp_sz   = u32(hdr + 16);
        uint32_t uncomp_sz = u32(hdr + 20);
        uint16_t fname_len = u16(hdr + 24);
        uint16_t extra_len = u16(hdr + 26);
        uint16_t comm_len  = u16(hdr + 28);
        uint32_t lhdr_off  = u32(hdr + 38);

        std::string fname(fname_len, '\0');
        f.read(&fname[0], fname_len);
        f.seekg(extra_len + comm_len, std::ios::cur);

        if (fname != entry_name) continue;

        // Found — read past local file header to get data offset
        f.seekg(lhdr_off + 26);
        char lh[4]; f.read(lh, 4);
        uint16_t lfname = u16(lh);
        uint16_t lextra = u16(lh + 2);
        f.seekg(lfname + lextra, std::ios::cur);

        std::string comp(comp_sz, '\0');
        f.read(&comp[0], comp_sz);
        if (!f) return "";

        if (method == 0) return comp; // stored, no compression

        if (method == 8) { // DEFLATE
            std::string out(uncomp_sz, '\0');
            z_stream zs = {};
            zs.next_in  = reinterpret_cast<Bytef*>(&comp[0]);
            zs.avail_in = comp_sz;
            zs.next_out = reinterpret_cast<Bytef*>(&out[0]);
            zs.avail_out = uncomp_sz;
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return "";
            int ret = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (ret != Z_STREAM_END) return "";
            return out;
        }
        return ""; // unsupported compression method
    }
    return "";
}

static std::vector<std::string> zip_list_entries(const std::string& zip_path) {
    std::ifstream f(zip_path, std::ios::binary);
    std::vector<std::string> entries;
    if (!f) return entries;

    f.seekg(0, std::ios::end);
    std::streamsize file_size = f.tellg();
    if (file_size < 22) return entries;

    std::streamsize search_start = std::max(std::streamsize(0), file_size - 65557);
    f.seekg(search_start);
    std::string tail(file_size - search_start, '\0');
    f.read(&tail[0], tail.size());

    int eocd_pos = -1;
    for (int i = (int)tail.size() - 22; i >= 0; --i) {
        if ((uint8_t)tail[i]==0x50 && (uint8_t)tail[i+1]==0x4b &&
            (uint8_t)tail[i+2]==0x05 && (uint8_t)tail[i+3]==0x06) {
            eocd_pos = i; break;
        }
    }
    if (eocd_pos < 0) return entries;

    auto u16 = [](const char* b) -> uint16_t { return (uint8_t)b[0] | ((uint8_t)b[1] << 8); };
    auto u32 = [](const char* b) -> uint32_t {
        return (uint8_t)b[0] | ((uint8_t)b[1] << 8) | ((uint8_t)b[2] << 16) | ((uint8_t)b[3] << 24);
    };

    uint32_t cd_offset = u32(&tail[eocd_pos + 16]);
    uint16_t cd_count  = u16(&tail[eocd_pos + 8]);

    f.clear();
    f.seekg(cd_offset);
    for (int i = 0; i < cd_count; ++i) {
        char sig[4]; f.read(sig, 4);
        if (sig[0]!='P'||sig[1]!='K'||sig[2]!=1||sig[3]!=2) break;
        char hdr[42]; f.read(hdr, 42);
        uint16_t fname_len = u16(hdr + 24);
        uint16_t extra_len = u16(hdr + 26);
        uint16_t comm_len  = u16(hdr + 28);
        std::string fname(fname_len, '\0');
        f.read(&fname[0], fname_len);
        f.seekg(extra_len + comm_len, std::ios::cur);
        entries.push_back(fname);
    }
    return entries;
}

// ─────────────────────────────────────────────────────────────────────────────

static std::string try_docx(const std::string& path) {
    std::string xml = zip_read_entry(path, "word/document.xml");
    if (xml.empty()) return "";
    return strip_xml_tags(xml);
}

static std::string try_pptx(const std::string& path) {
    auto entries = zip_list_entries(path);
    std::vector<std::string> slides;
    for (const auto& e : entries)
        if (e.find("ppt/slides/slide") == 0 && e.size() > 4 &&
            e.substr(e.size()-4) == ".xml") slides.push_back(e);
    std::sort(slides.begin(), slides.end(), [](const std::string& a, const std::string& b) {
        auto num = [](const std::string& s) {
            auto d = s.rfind("slide"); int n = 0;
            if (d != std::string::npos) try { n = std::stoi(s.substr(d + 5)); } catch (...) {}
            return n;
        };
        return num(a) < num(b);
    });
    std::string result;
    for (const auto& slide : slides) {
        std::string xml = zip_read_entry(path, slide);
        if (!xml.empty()) result += strip_xml_tags(xml) + "\n";
    }
    return result;
}

static std::string try_xlsx(const std::string& path) {
    // 1. Parse sharedStrings.xml
    std::vector<std::string> shared;
    {
        std::string xml = zip_read_entry(path, "xl/sharedStrings.xml");
        if (!xml.empty()) {
            size_t pos = 0;
            while ((pos = xml.find("<t", pos)) != std::string::npos) {
                size_t gt = xml.find('>', pos);
                if (gt == std::string::npos) break;
                size_t end = xml.find("</t>", gt);
                if (end == std::string::npos) break;
                shared.push_back(xml.substr(gt + 1, end - gt - 1));
                pos = end + 4;
            }
        }
    }

    // 2. Get sheet list from ZIP entries
    std::vector<std::string> sheets;
    for (const auto& e : zip_list_entries(path))
        if (e.find("xl/worksheets/sheet") == 0 && e.size() > 4 &&
            e.substr(e.size()-4) == ".xml") sheets.push_back(e);
    std::sort(sheets.begin(), sheets.end());

    // col letter → 0-based index
    auto col_idx = [](const std::string& c) {
        int n = 0; for (char ch : c) n = n*26 + (std::toupper(ch)-'A'+1); return n-1;
    };

    // Parse one row_xml into a positional vector<string>
    auto parse_row = [&](const std::string& row_xml) -> std::vector<std::string> {
        std::vector<std::pair<std::string,std::string>> cells;
        size_t cpos = 0;
        while ((cpos = row_xml.find("<c ", cpos)) != std::string::npos) {
            size_t cend = row_xml.find("</c>", cpos);
            if (cend == std::string::npos) break;
            std::string cell = row_xml.substr(cpos, cend - cpos + 4);
            std::string ref, col;
            auto rr = cell.find("r=\"");
            if (rr != std::string::npos) { auto re = cell.find('"', rr+3); if (re!=std::string::npos) ref=cell.substr(rr+3,re-rr-3); }
            for (char c : ref) if (std::isalpha(c)) col += c;
            bool is_shared = cell.find("t=\"s\"") != std::string::npos;
            bool is_str    = cell.find("t=\"str\"")!=std::string::npos || cell.find("t=\"inlineStr\"")!=std::string::npos;
            bool is_bool   = cell.find("t=\"b\"") != std::string::npos;
            std::string val;
            auto vs=cell.find("<v>"),ve=cell.find("</v>");
            if (vs!=std::string::npos&&ve!=std::string::npos) val=cell.substr(vs+3,ve-vs-3);
            if (is_str) { auto ts=cell.find("<t>"),te=cell.find("</t>"); if(ts!=std::string::npos&&te!=std::string::npos) val=cell.substr(ts+3,te-ts-3); }
            if (is_shared && !val.empty()) { try { int i=std::stoi(val); if(i>=0&&i<(int)shared.size()) val=shared[i]; } catch (...) {} }
            if (is_bool) val=(val=="1")?"TRUE":"FALSE";
            cells.push_back({col,val});
            cpos=cend+4;
        }
        if (cells.empty()) return {};
        int max_c=0; for (auto& [c,v]:cells) max_c=std::max(max_c,col_idx(c));
        std::vector<std::string> row(max_c+1);
        for (auto& [c,v]:cells) { int i=col_idx(c); if(i>=0&&i<(int)row.size()) row[i]=v; }
        return row;
    };

    // Header row: all non-empty cells are non-numeric text (no pure number cells)
    auto looks_like_header = [](const std::vector<std::string>& row) {
        int cnt = 0;
        for (auto& v : row) {
            if (v.empty()) continue;
            // any pure-number cell → data row, not header
            bool is_num = true;
            for (char c : v) if (!std::isdigit(c) && c != '-' && c != '.') { is_num = false; break; }
            if (is_num) return false;
            if (v.size() < 80) cnt++;
        }
        return cnt >= 2;
    };

    // Convert column index to Excel letter (0=A, 1=B, 25=Z, 26=AA, ...)
    auto col_letter = [](int n) -> std::string {
        std::string s;
        n++;
        while (n > 0) { n--; s = char('A' + n%26) + s; n /= 26; }
        return s;
    };

    // 3. Parse each sheet with column-annotated output
    std::string result;
    for (const auto& sheet : sheets) {
        std::string xml = zip_read_entry(path, sheet);
        if (xml.empty()) continue;
        if (sheets.size() > 1) result += "--- " + sheet + " ---\n";

        // Collect all rows
        std::vector<std::vector<std::string>> all_rows;
        size_t rpos = 0;
        while ((rpos = xml.find("<row ", rpos)) != std::string::npos) {
            size_t rend = xml.find("</row>", rpos);
            if (rend == std::string::npos) break;
            auto row = parse_row(xml.substr(rpos, rend - rpos + 6));
            all_rows.push_back(row);
            rpos = rend + 6;
        }

        // Track most-recent header row — used to label data columns.
        // For multi-section tables (Epoca I | II | III side-by-side) this makes
        // column membership explicit: "Tecnologia Epoca I" at col B means
        // col B = card name for Era I, col C = its Valore, etc.
        std::vector<std::string> col_headers;

        for (auto& row : all_rows) {
            bool any = false; for (auto& v : row) if (!v.empty()) { any=true; break; }
            if (!any) { result += "\n"; continue; }

            if (looks_like_header(row)) {
                // Update column label map
                if (row.size() > col_headers.size()) col_headers.resize(row.size());
                for (size_t i = 0; i < row.size(); ++i)
                    if (!row[i].empty()) col_headers[i] = row[i];
                // Emit: [HEADER] A=Seme | B=Tecnologia Epoca I | C=Valore | ...
                result += "[HEADER] ";
                bool first = true;
                for (size_t i = 0; i < row.size(); ++i) {
                    if (row[i].empty()) continue;
                    if (!first) result += " | ";
                    result += col_letter(i) + "=" + row[i];
                    first = false;
                }
                result += "\n";
            } else {
                // Data row: emit as COLNAME=value using the header map.
                // Column letter used when no header label available.
                bool first = true;
                for (size_t i = 0; i < row.size(); ++i) {
                    if (row[i].empty()) continue;
                    if (!first) result += " | ";
                    std::string label = (i < col_headers.size() && !col_headers[i].empty())
                        ? col_headers[i] : col_letter(i);
                    result += label + "=" + row[i];
                    first = false;
                }
                result += "\n";
            }
        }
        result += '\n';
    }
    return result;
}

void run_init(const std::string& folder, std::vector<Message>& design_hist) {
    if (!fs::exists(folder)) {
        std::cerr << C::RED << "[ERROR] Folder not found: " << folder << C::R << "\n";
        return;
    }

    say(Agent::MECHANIC, "Scanning " + fs::absolute(folder).string() + " ...");

    // ── Collect file content ─────────────────────────────────────────────────
    const size_t MAX_BYTES = 80000;
    size_t total = 0;
    std::string context;
    std::vector<std::string> found, skipped;

    for (const auto& e : fs::recursive_directory_iterator(folder,
             fs::directory_options::skip_permission_denied)) {
        if (!e.is_regular_file()) continue;
        std::string ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        std::string rel = fs::relative(e.path(), folder).string();

        // Skip hidden, build artifacts, meeple own files
        if (rel[0] == '.' || rel.find("build/") == 0 || rel.find("sessions/") == 0) continue;
        if (rel == "MEEPLE.md" || rel == "design_history.json" || rel == "design_brief.md" ||
            rel == "meeple_settings.json" || rel == "meeple_debug.log") continue;

        // On macOS: skip iCloud-offloaded files (not downloaded locally)
#ifdef __APPLE__
        {
            struct stat st;
            if (::stat(e.path().string().c_str(), &st) == 0 &&
                st.st_size > 512 && st.st_blocks == 0) {
                skipped.push_back(rel + " (iCloud — not downloaded locally; open in Finder to download first)");
                continue;
            }
        }
#endif

        // Skip unsupported types silently (images, binaries, etc.)
        static const std::set<std::string> supported_exts =
            {".txt",".md",".lua",".json",".pdf",".docx",".pptx",".xlsx"};
        if (supported_exts.find(ext) == supported_exts.end()) {
            continue;
        }

        nc_out(C::GRY + "  Reading: " + rel + C::R + "\n");
        std::string content;
        if (ext == ".txt" || ext == ".md" || ext == ".lua" || ext == ".json") {
            content = read_file_text(e.path().string());
        } else if (ext == ".pdf") {
            content = try_pdftotext(e.path().string());
            if (content.empty()) { skipped.push_back(rel + " (pdftotext not found or failed)"); continue; }
        } else if (ext == ".docx") {
            content = try_docx(e.path().string());
            if (content.empty()) { skipped.push_back(rel + " (parse failed)"); continue; }
        } else if (ext == ".pptx") {
            content = try_pptx(e.path().string());
            if (content.empty()) { skipped.push_back(rel + " (parse failed)"); continue; }
        } else if (ext == ".xlsx") {
            content = try_xlsx(e.path().string());
            if (content.empty()) { skipped.push_back(rel + " (parse failed)"); continue; }
        }

        if (total + content.size() > MAX_BYTES) {
            skipped.push_back(rel + " (budget exceeded)");
            continue;
        }

        context += "=== " + rel + " ===\n" + content + "\n\n";
        total += content.size();
        found.push_back(rel);
    }

    if (context.empty()) {
        say(Agent::MECHANIC, "No readable files found. Supported: .txt .md .lua .json .pdf .docx .pptx .xlsx");
        return;
    }

    {
        std::string msg = "Read " + std::to_string(found.size()) + " file(s) ("
                          + std::to_string(total) + " bytes)";
        if (!skipped.empty()) {
            msg += "\nSkipped:";
            for (const auto& s : skipped) msg += " " + s;
        }
        nc_out(C::GRY + msg + C::R + "\n");
    }

    // ── MECHANIC: analyze materials ──────────────────────────────────────────
    say(Agent::MECHANIC, C::GRY + "Analyzing materials..." + C::R);

    std::string mechanic_prompt =
        "Analyze these board game design materials and provide:\n"
        "1. Game name and concept (1-2 sentences)\n"
        "2. Key mechanics identified\n"
        "3. Player count and target audience\n"
        "4. Core design challenges\n"
        "5. What is clearly defined vs what needs design work\n\n"
        "Materials:\n" + context;

    std::string mechanic_reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                           PROMPT_MECHANIC, {}, mechanic_prompt);
    say(Agent::MECHANIC, mechanic_reply);

    // Check for key error
    if (mechanic_reply.rfind("[ERROR]", 0) == 0) return;

    // ── CODER: generate skeleton ─────────────────────────────────────────────
    say(Agent::CODER, C::GRY + "Generating Lua skeleton..." + C::R);

    std::string coder_prompt =
        "Based on this game analysis, generate a complete Lua script skeleton.\n"
        "Include ALL mandatory MeepleMind interface functions.\n"
        "Fill what you know from the materials. Use TODO comments for unknowns.\n"
        "Include empty stubs for get_card_definitions() and get_board_definition().\n"
        "Output ONLY the Lua code inside a ```lua code block. No prose before or after.\n\n"
        "Game analysis:\n" + mechanic_reply + "\n\n"
        "Source materials:\n" + context;

    std::string coder_reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                        PROMPT_CODER, {}, coder_prompt);
    say(Agent::CODER, coder_reply);

    // Extract Lua code block and save to scripts/
    {
        std::string lua_code;
        // Try ```lua fence first, then generic ```
        for (const char* fence : {"```lua\n", "```lua\r\n", "```\n", "```\r\n"}) {
            auto s = coder_reply.find(fence);
            if (s != std::string::npos) {
                s = coder_reply.find('\n', s) + 1;
                auto e = coder_reply.find("\n```", s);
                if (e != std::string::npos) { lua_code = coder_reply.substr(s, e - s + 1); break; }
            }
        }
        // Fallback: if reply looks like raw Lua (has "function " and "end")
        if (lua_code.empty() &&
            coder_reply.find("function ") != std::string::npos &&
            coder_reply.find("end") != std::string::npos)
            lua_code = coder_reply;

        if (!lua_code.empty()) {
            // Derive filename from name field in game info
            std::string base_name;
            std::string game_title_raw; // human-readable title for UI
            for (const char* pat : {"name = \"", "name=\""}) {
                auto p = lua_code.find(pat);
                if (p != std::string::npos) {
                    p += std::strlen(pat);
                    auto e = lua_code.find('"', p);
                    if (e != std::string::npos) {
                        game_title_raw = lua_code.substr(p, e - p);
                        for (char c : game_title_raw) {
                            if (std::isalnum(c)) base_name += std::tolower(c);
                            else if (c == ' ' || c == '-') base_name += '_';
                        }
                        break;
                    }
                }
            }
            if (base_name.empty()) {
                // fallback: sanitized folder name
                std::string fname = fs::path(fs::absolute(folder)).filename().string();
                for (char c : fname)
                    if (std::isalnum(c)) base_name += std::tolower(c);
                    else if (c == ' ' || c == '-') base_name += '_';
                game_title_raw = fname;
            }
            if (base_name.empty()) { base_name = "game"; game_title_raw = "Game"; }
            // Set project title from the game name
            if (!game_title_raw.empty()) {
                g_cfg.project_title = game_title_raw;
                save_settings();
                if (g_web_mode) g_web.push("project_title", game_title_raw);
            }

            std::string script_name = base_name + "_logic.lua";
            std::string script_path = g_cfg.scripts_path + script_name;
            fs::create_directories(g_cfg.scripts_path);
            std::ofstream sf(script_path);
            if (sf) {
                sf << lua_code;
                sf.close();
                g_cfg.active_script = script_name;
                save_settings();
                say(Agent::CODER, "Script saved to `" + script_path + "`");
            } else {
                nc_err("[CODER] Failed to write " + script_path + "\n");
            }
        }
    }

    // ── Save MEEPLE.md ───────────────────────────────────────────────────────
    std::string meeple_md = (folder == "." ? "" : folder + "/") + "MEEPLE.md";
    {
        std::ofstream f(meeple_md);
        f << "# MeepleMind Project\n\n"
          << "## Game Analysis\n\n" << mechanic_reply << "\n\n"
          << "## Source Files\n\n";
        for (const auto& fn : found) f << "- " << fn << "\n";
        if (!skipped.empty()) {
            f << "\n### Skipped\n";
            for (const auto& s : skipped) f << "- " << s << "\n";
        }
    }
    std::cout << "\n" << C::GRN << "  Saved → " << meeple_md << C::R << "\n";

    // ── Update history ───────────────────────────────────────────────────────
    design_hist.push_back({"user", "/init " + folder, ""});
    design_hist.push_back({"assistant",
        "[MECHANIC]\n" + mechanic_reply + "\n[CODER]\n" + coder_reply, ""});

    say(Agent::ORCHESTRATOR,
        "Project initialized. Context loaded into design history.\n"
        "Continue with: chat to refine design, /sim to test, /analyze after simulation.");
}

// ─── Banner & help ───────────────────────────────────────────────────────────

void print_banner() {
    std::string s;
    s += C::B + C::CYN;
    s += "\n";
    s += "  ███╗   ███╗███████╗███████╗██████╗ ██╗     ███████╗\n";
    s += "  ████╗ ████║██╔════╝██╔════╝██╔══██╗██║     ██╔════╝\n";
    s += "  ██╔████╔██║█████╗  █████╗  ██████╔╝██║     █████╗  \n";
    s += "  ██║╚██╔╝██║██╔══╝  ██╔══╝  ██╔═══╝ ██║     ██╔══╝  \n";
    s += "  ██║ ╚═╝ ██║███████╗███████╗██║     ███████╗███████╗ \n";
    s += "  ╚═╝     ╚═╝╚══════╝╚══════╝╚═╝     ╚══════╝╚══════╝\n";
    s += C::R + C::GRY;
    s += "  Board Game Design & Balance Testing — multi-agent\n";
    s += C::R + "\n";
    nc_out(s);
}

void print_startup_status() {
    std::string prov = provider_to_str(g_cfg.design_provider);
    std::string s;
    s += C::B + "Active provider: " + C::R + prov
       + C::GRY + "  model: " + g_cfg.design_model + C::R + "\n";

    bool key_ok = false;
    std::string fix_cmd;
    switch (g_cfg.design_provider) {
        case AIProvider::OLLAMA:
            key_ok = true;
            s += C::GRY + "  Ollama endpoint: " + ollama_baseUrl
               + "  (change: /set ollama_url <url>)\n" + C::R;
            break;
        case AIProvider::OPENROUTER:
            key_ok  = !openrouter_api_key.empty();
            fix_cmd = "/set or_key sk-or-...";
            break;
        case AIProvider::CLAUDE:
            key_ok  = !claude_api_key.empty();
            fix_cmd = "/set claude_key sk-ant-...";
            break;
        case AIProvider::OPENAI:
            key_ok  = !openai_api_key.empty();
            fix_cmd = "/set openai_key sk-...";
            break;
        case AIProvider::GEMINI:
            key_ok  = !gemini_key.empty();
            fix_cmd = "/set gemini_key <key>";
            break;
    }

    if (!key_ok) {
        s += C::YLW + "  [!] No API key set for " + prov + ".\n"
           + "      Fix: " + fix_cmd + "\n"
           + "      Then: /set provider <ollama|openrouter|claude|openai|gemini>\n"
           + C::R;
    } else if (g_cfg.design_provider != AIProvider::OLLAMA) {
        s += C::GRN + "  [ok] API key configured.\n" + C::R;
    }
    s += "\n";
    nc_out(s);
}

void print_help() {
    std::string s;
    s += C::B + "Commands\n" + C::R;
    s += "  /init [folder]               scan folder, analyze materials, bootstrap project\n";
    s += "  /scripts                     list available Lua scripts\n";
    s += "  /load <script.lua>           set active script\n";
    s += "  /view <file.md>              display a document in the right panel\n";
    s += "  /view close                  close the document panel\n";
    s += "  /title [name]                show or set project title in the UI\n";
    s += "  /sim [N] p1:<profile> p2:<profile> ...  simulate N games using named profiles\n";
  s += "    e.g. /sim 20 p1:gemini p2:haiku  |  /sim p1:human p2:gemini  (use /profiles)\n";
    s += "  /resume [session.jsonl]      resume game from last saved turn\n";
    s += "  /analyze [session.jsonl]     stats + qualitative feedback\n";
    s += "  /settings                    show current config\n";
    s += "  /set                         list all settable keys\n";
    s += "  /set <key> <value>           change a setting\n";
    s += "  /clear                       clear design history (deletes saved history)\n";
    s += "  /compact                     summarize history via LLM to save context\n";
    s += "  /designer [show|add|del|clear]  view/edit persistent designer profile\n";
    s += "  /interview [concept|mechanic|balance|feeling]  structured design Q&A\n";
    s += "  /design [reset|status|skip]  guided pipeline: concept→mechanics→prototype→simulate→analyze→rulebook\n";
    s += "  /rules                       write the player-facing rulebook (<game>_rules.md) from the active script\n";
    s += "  /help                        this message\n";
    s += "  /quit                        exit\n";
    s += "\n";
    s += C::B + "Direct agent routing\n" + C::R;
    s += "  @mechanic <msg>              board game mechanics expert\n";
    s += "  @coder <msg>                 Lua code writer\n";
    s += "  @sim <msg>                   simulation config\n";
    s += "  @balance <msg>               statistical analyst\n";
    s += "  @playtester <msg>            qualitative feedback\n";
    s += "\n";
    s += C::B + "Natural language (no prefix needed)\n" + C::R;
    s += "  Routed by ORCHESTRATOR — type anything in Italian or English\n";
    s += C::GRY + "  Tip: 'gioca ad azul contro gemini' / 'play azul against gemini'\n" + C::R;
    s += "\n";
    s += C::B + "AI profiles\n" + C::R;
    s += "  /profiles                    list configured AI profiles\n";
    s += "  /profile add <n> <prov> <m>  add: /profile add gemini openrouter google/gemini-2.0-flash-exp\n";
    s += "  /profile del <name>          remove a profile\n";
    s += "  /debug [on|off|path]         toggle debug log (default: meeple_debug.log)\n";
    s += "  /display                     toggle LLM-rendered HTML game display (AI generates visual board)\n";
    s += "  /display save [name]         save current renderer to scripts/renderers/\n";
    s += "  /display load <name>         load saved renderer (skips LLM generation)\n";
    s += "  /display list                list saved renderers for current game\n";
    s += "  /display refine <instr>      ask LLM to modify current renderer\n";
    s += "\n";
    nc_out(s);
}

// ─── /sim command parser ─────────────────────────────────────────────────────
// Format: /sim [N] p1:profilename p2:profilename ...
// "human" is always valid. Profile names are looked up from g_cfg.ai_profiles.

SimConfig parse_sim_command(const std::string& args,
                             std::vector<Message>& /*design_hist*/) {
    SimConfig cfg;
    cfg.script = g_cfg.active_script;

    // Parse one player token "pid:profilename"
    // Returns error string or empty on success.
    auto parse_player_token = [&](const std::string& tok) -> std::string {
        auto colon = tok.find(':');
        if (colon == std::string::npos) return "";  // not a player token
        std::string pid  = tok.substr(0, colon);
        std::string prof = tok.substr(colon + 1);
        if (prof.empty()) return "Missing profile for " + pid;

        PlayerCfg pc;
        pc.id = pid;
        if (prof == "human" || prof == "HUMAN") {
            pc.is_human = true;
        } else {
            std::string err = resolve_profile_to_player(prof, pc);
            if (!err.empty()) return err;
        }
        cfg.players.push_back(pc);
        return "";
    };

    std::istringstream ss(args);
    std::string tok;
    ss >> tok;

    bool is_structured = false;

    // First token: number → game count
    try { cfg.num_games = std::stoi(tok); is_structured = true; ss >> tok; } catch (...) {}

    // If first (or next) token is a player spec
    if (tok.find(':') != std::string::npos) {
        is_structured = true;
        if (cfg.num_games == 0) cfg.num_games = 1;
        std::string err = parse_player_token(tok);
        if (!err.empty()) { nc_err(err + "\n"); return cfg; }
    }

    if (is_structured) {
        while (ss >> tok) {
            if (tok.find(':') != std::string::npos) {
                std::string err = parse_player_token(tok);
                if (!err.empty()) nc_err(err + "\n");
            }
        }
        return cfg;
    }

    // Not structured: just a number? → show help
    nc_err("Usage: /sim [N] p1:profilename p2:profilename\n"
           "Use /profiles to see available profile names. Example:\n"
           "  /sim p1:human p2:gemini\n"
           "  /sim 50 p1:gemini p2:haiku\n");
    return cfg;
}

// ─── /analyze command ────────────────────────────────────────────────────────

void run_resume(const std::string& session_file) {
    if (!fs::exists(session_file)) {
        nc_err("[ERROR] Session file not found: " + session_file + "\n");
        return;
    }

    SessionHeader hdr = read_session_header(session_file);
    if (!hdr.valid) {
        nc_err("[WARN] No header found (old session format). Cannot resume — use /load + /sim.\n");
        return;
    }

    if (!fs::exists(g_cfg.scripts_path + hdr.script)) {
        nc_err(C::RED + "[ERROR] Script not found: " + hdr.script + C::R + "\n");
        return;
    }

    std::string s = C::B + "[SIM] Resuming session\n" + C::R
                  + "  Script:  " + hdr.script + "\n"
                  + "  Players: ";
    for (size_t i = 0; i < hdr.players.size(); i++) {
        const auto& p = hdr.players[i];
        s += p.id + ":" + (p.is_human ? "human"
             : provider_to_str(p.provider) + "/" + p.model);
        if (i + 1 < hdr.players.size()) s += "  ";
    }
    s += "\n";
    nc_out(s);

    SimConfig cfg;
    cfg.script      = hdr.script;
    cfg.num_games   = 1;
    cfg.players     = hdr.players;
    cfg.resume_from = session_file;

    g_cfg.active_script = hdr.script;
    run_simulation(cfg);
}

// ─── Analysis infrastructure ─────────────────────────────────────────────────

struct AnalysisConfig {
    struct MetricDef {
        std::string name;
        std::string path;        // dot-separated path from player object
        bool per_player = false;
        std::string type;        // "value" | "array_len" | "wall_count"
    };
    std::map<std::string, std::vector<std::string>> intent_keywords;
    std::map<std::string, std::vector<std::string>> error_categories;
    std::vector<MetricDef> state_metrics;
    bool available = false;
};

static AnalysisConfig load_analysis_config(const std::string& script_path) {
    AnalysisConfig cfg;
    if (script_path.empty() || !fs::exists(script_path)) return cfg;
    try {
        sol::state lua;
        lua.open_libraries(sol::lib::base, sol::lib::package,
                           sol::lib::string, sol::lib::table, sol::lib::math);
        std::string dir = script_path.substr(0, script_path.rfind('/') + 1);
        try { lua["package"]["path"] = dir + "lib/?.lua;" + lua["package"]["path"].get<std::string>(); } catch (...) {}
        lua.set_function("print", [](sol::variadic_args) {});
        lua.script_file(script_path);

        sol::protected_function gac = lua["get_analysis_config"];
        if (!gac.valid()) return cfg;
        auto res = gac();
        if (!res.valid()) return cfg;
        sol::table t = res;

        if (auto ik = t.get<sol::optional<sol::table>>("intent_keywords")) {
            for (auto& [k, v] : *ik) {
                std::string intent = k.as<std::string>();
                for (auto& [_, kw] : v.as<sol::table>())
                    cfg.intent_keywords[intent].push_back(kw.as<std::string>());
            }
        }
        if (auto ec = t.get<sol::optional<sol::table>>("error_categories")) {
            for (auto& [k, v] : *ec) {
                std::string cat = k.as<std::string>();
                for (auto& [_, kw] : v.as<sol::table>())
                    cfg.error_categories[cat].push_back(kw.as<std::string>());
            }
        }
        if (auto sm = t.get<sol::optional<sol::table>>("state_metrics")) {
            for (auto& [_, mv] : *sm) {
                sol::table m = mv.as<sol::table>();
                AnalysisConfig::MetricDef def;
                def.name       = m.get_or<std::string>("name", "");
                def.path       = m.get_or<std::string>("path", "");
                def.per_player = m.get_or("per_player", false);
                def.type       = m.get_or<std::string>("type", "value");
                if (!def.name.empty() && !def.path.empty())
                    cfg.state_metrics.push_back(def);
            }
        }
        cfg.available = true;
    } catch (...) {}
    return cfg;
}

static json nav_path(const json& root, const std::string& path) {
    json cur = root;
    std::string p = path;
    while (!p.empty() && cur.is_object()) {
        auto dot = p.find('.');
        std::string key = dot == std::string::npos ? p : p.substr(0, dot);
        p = dot == std::string::npos ? "" : p.substr(dot + 1);
        if (!cur.contains(key)) return nullptr;
        cur = cur[key];
    }
    return cur;
}

static double extract_metric(const json& state, const AnalysisConfig::MetricDef& def,
                              const std::string& player_id) {
    try {
        if (def.per_player) {
            if (!state.contains("players")) return 0;
            for (auto& p : state["players"]) {
                if (p.value("id", "") != player_id) continue;
                json val = nav_path(p, def.path);
                if (def.type == "array_len") return val.is_array() ? (double)val.size() : 0;
                if (def.type == "wall_count") {
                    if (!val.is_array()) return 0;
                    int cnt = 0;
                    for (auto& row : val)
                        if (row.is_array())
                            for (auto& cell : row)
                                if (!cell.is_null() && cell != false && !(cell.is_boolean() && !cell.get<bool>())) cnt++;
                    return (double)cnt;
                }
                return val.is_number() ? val.get<double>() : 0;
            }
        } else {
            json val = nav_path(state, def.path);
            if (def.type == "array_len") return val.is_array() ? (double)val.size() : 0;
            return val.is_number() ? val.get<double>() : 0;
        }
    } catch (...) {}
    return 0;
}

static std::map<std::string, bool> detect_intents(
    const std::string& thought,
    const std::map<std::string, std::vector<std::string>>& keywords)
{
    std::string lower = thought;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    std::map<std::string, bool> out;
    for (auto& [intent, kws] : keywords) {
        out[intent] = false;
        for (auto& kw : kws) {
            std::string kl = kw;
            std::transform(kl.begin(), kl.end(), kl.begin(), ::tolower);
            if (lower.find(kl) != std::string::npos) { out[intent] = true; break; }
        }
    }
    return out;
}

static std::string categorize_error(
    const std::string& err,
    const std::map<std::string, std::vector<std::string>>& cats)
{
    std::string lower = err;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    for (auto& [cat, kws] : cats)
        for (auto& kw : kws) {
            std::string kl = kw;
            std::transform(kl.begin(), kl.end(), kl.begin(), ::tolower);
            if (lower.find(kl) != std::string::npos) return cat;
        }
    return "other";
}

static std::string extract_thought(const std::string& response_json) {
    try {
        auto j = json::parse(response_json);
        for (auto* key : {"strategic_thought","pensiero_strategico","thought","reasoning","chain_of_thought"})
            if (j.contains(key) && j[key].is_string()) return j[key].get<std::string>();
    } catch (...) {}
    return "";
}

// Expand glob patterns into concrete file paths
static std::vector<std::string> resolve_files(const std::vector<std::string>& args) {
    std::vector<std::string> result;
    for (auto& arg : args) {
        if (arg.find('*') == std::string::npos && arg.find('?') == std::string::npos) {
            result.push_back(arg);
            continue;
        }
        std::string dir = ".";
        std::string pat = arg;
        auto slash = arg.rfind('/');
        if (slash != std::string::npos) { dir = arg.substr(0, slash); pat = arg.substr(slash + 1); }
        std::string re;
        for (char c : pat) {
            if      (c == '*') re += ".*";
            else if (c == '?') re += ".";
            else if (c == '.') re += "\\.";
            else if (c == '+') re += "\\+";
            else               re += c;
        }
        try {
            std::regex rx(re);
            for (auto& e : fs::directory_iterator(dir)) {
                if (!e.is_regular_file()) continue;
                if (std::regex_match(e.path().filename().string(), rx))
                    result.push_back(e.path().string());
            }
        } catch (...) {}
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

struct PlayerAgg {
    std::string id;
    int wins = 0;
    int turns = 0;     // accepted turns
    int retries = 0;   // failed attempts
    std::map<std::string, int> intent_counts;
    std::map<std::string, int> error_cat_counts;
    std::vector<double> end_scores;
    std::vector<std::string> thought_samples;  // up to 5
};

// out_json (optional): structured copy of the aggregates for the web
// analysis dashboard (/api/analysis).
static std::string build_analysis_summary(
    const std::vector<std::string>& files,
    const AnalysisConfig& cfg,
    const std::string& game_name,
    json* out_json = nullptr)
{
    std::map<std::string, PlayerAgg> players;
    std::vector<std::string> player_order;
    int total_games = 0;
    std::vector<int> turns_per_game;
    // last state seen per player within a game (reset on game_end)
    std::map<std::string, std::string> last_state;
    // thought sample counter: interleave players
    int sample_idx = 0;

    for (auto& file : files) {
        std::ifstream in(file);
        if (!in.is_open()) continue;
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            try {
                auto j = json::parse(line);
                std::string type = j.value("type", "");

                if (type == "header") {
                    if (j.contains("players")) {
                        for (auto& p : j["players"]) {
                            std::string pid = p.value("id", "?");
                            if (!players.count(pid)) {
                                players[pid].id = pid;
                                player_order.push_back(pid);
                            }
                        }
                    }
                    continue;
                }

                if (type == "game_end") {
                    total_games++;
                    int gt = j.value("turns", 0);
                    if (gt > 0) turns_per_game.push_back(gt);
                    std::string winner = (j.contains("winner") && !j["winner"].is_null())
                                        ? j["winner"].get<std::string>() : "";
                    if (!winner.empty() && players.count(winner)) players[winner].wins++;
                    // Extract end-game scores from last known state
                    for (auto& [pid, sstr] : last_state) {
                        try {
                            auto st = json::parse(sstr);
                            if (st.contains("players"))
                                for (auto& p : st["players"])
                                    if (p.value("id","") == pid && players.count(pid))
                                        players[pid].end_scores.push_back(
                                            p.value("board", json{}).value("score", 0.0));
                        } catch (...) {}
                    }
                    last_state.clear();
                    continue;
                }

                // Turn record
                std::string pid    = j.value("player_id", "?");
                bool accepted      = j.value("accepted", false);
                int retry          = j.value("retry_num", 0);
                std::string err    = j.value("error_msg", "");
                std::string state  = j.value("state_after", "");
                std::string resp   = j.value("response", "");

                if (!players.count(pid)) { players[pid].id = pid; player_order.push_back(pid); }
                auto& agg = players[pid];

                if (accepted) {
                    agg.turns++;
                    if (!state.empty()) last_state[pid] = state;
                }
                if (retry > 0) {
                    agg.retries += retry;
                    if (!err.empty() && !cfg.error_categories.empty())
                        agg.error_cat_counts[categorize_error(err, cfg.error_categories)]++;
                }

                if (accepted && !resp.empty()) {
                    std::string thought = extract_thought(resp);
                    if (!thought.empty()) {
                        if (!cfg.intent_keywords.empty()) {
                            auto intents = detect_intents(thought, cfg.intent_keywords);
                            for (auto& [intent, hit] : intents)
                                if (hit) agg.intent_counts[intent]++;
                        }
                        // Keep up to 5 samples total, interleaved across players
                        if ((int)agg.thought_samples.size() < 3 && (sample_idx++ % 3 == 0 || agg.thought_samples.empty())) {
                            std::string s = thought.size() > 110 ? thought.substr(0, 110) + "..." : thought;
                            agg.thought_samples.push_back("[" + pid + "]: \"" + s + "\"");
                        }
                    }
                }
            } catch (...) {}
        }
    }

    // Remove duplicate player entries
    {
        std::set<std::string> seen;
        std::vector<std::string> dedup;
        for (auto& p : player_order) if (seen.insert(p).second) dedup.push_back(p);
        player_order = dedup;
    }

    std::ostringstream out;
    out << "═══ ANALYSIS: " << game_name;
    if (total_games > 0) out << " | " << total_games << " games";
    if (files.size() > 1) out << " across " << files.size() << " sessions";
    out << " ═══\n\n";

    // Win rates
    out << "WIN RATES:\n";
    for (auto& pid : player_order) {
        auto& agg = players[pid];
        double pct = total_games > 0 ? 100.0 * agg.wins / total_games : 0;
        out << "  " << pid << ": " << agg.wins << "/" << total_games
            << " (" << std::fixed << std::setprecision(1) << pct << "%)";
        if (total_games >= 5 && pct > 60) out << " ⚠ DOMINANT";
        out << "\n";
    }

    // Avg turns per game
    if (!turns_per_game.empty()) {
        double avg = 0; for (int t : turns_per_game) avg += t;
        avg /= turns_per_game.size();
        out << "\nAVG TURNS/GAME: " << std::fixed << std::setprecision(1) << avg << "\n";
    }

    // End-game scores
    bool has_scores = false;
    for (auto& pid : player_order) if (!players[pid].end_scores.empty()) { has_scores = true; break; }
    if (has_scores) {
        out << "\nFINAL SCORES (avg):\n";
        for (auto& pid : player_order) {
            auto& agg = players[pid];
            if (agg.end_scores.empty()) continue;
            double avg = 0; for (double s : agg.end_scores) avg += s;
            avg /= agg.end_scores.size();
            out << "  " << pid << ": " << std::fixed << std::setprecision(1) << avg << " pts\n";
        }
    }

    // State metrics (from config)
    for (auto& def : cfg.state_metrics) {
        if (!def.per_player) continue;
        bool any = false;
        std::ostringstream mline;
        mline << "\n" << def.name << " (avg):";
        for (auto& pid : player_order) {
            auto& agg = players[pid];
            if (agg.end_scores.empty()) continue;  // only players with end states
            // Already aggregated via end_scores path; for other metrics we'd need separate accumulation
            // Skipping here — scores already shown above, other metrics need per-turn accumulation
            (void)agg;
            any = true;
        }
        (void)any; (void)mline;
        // Note: wall_count and floor_len would need per-turn tracking;
        // scores already captured via end_scores. Extend here if needed.
    }

    // Retry rates
    out << "\nRETRY RATE:\n";
    for (auto& pid : player_order) {
        auto& agg = players[pid];
        int total = agg.turns + agg.retries;
        double rate = total > 0 ? 100.0 * agg.retries / total : 0;
        out << "  " << pid << ": " << std::fixed << std::setprecision(1) << rate << "%";
        if (rate > 10) out << " ⚠";
        out << "\n";
    }

    // Error categories
    bool has_errors = false;
    for (auto& pid : player_order) if (!players[pid].error_cat_counts.empty()) { has_errors = true; break; }
    if (has_errors) {
        out << "\nERROR TYPES (when invalid move):\n";
        for (auto& pid : player_order) {
            auto& agg = players[pid];
            if (agg.error_cat_counts.empty()) continue;
            int total = 0; for (auto& [_, c] : agg.error_cat_counts) total += c;
            out << "  " << pid << ":";
            for (auto& [cat, cnt] : agg.error_cat_counts)
                out << "  " << cat << "=" << std::fixed << std::setprecision(0)
                    << (100.0 * cnt / std::max(1, total)) << "%";
            out << "\n";
        }
    }

    // Intent rates
    if (!cfg.intent_keywords.empty()) {
        out << "\nINTENT RATES (from strategic_thought):\n";
        std::set<std::string> all_intents;
        for (auto& [k, _] : cfg.intent_keywords) all_intents.insert(k);
        for (auto& intent : all_intents) {
            out << "  " << intent << ":";
            for (auto& pid : player_order) {
                auto& agg = players[pid];
                int cnt = agg.intent_counts.count(intent) ? agg.intent_counts.at(intent) : 0;
                double rate = agg.turns > 0 ? 100.0 * cnt / agg.turns : 0;
                out << "  " << pid << "=" << std::fixed << std::setprecision(0) << rate << "%";
            }
            out << "\n";
        }
    }

    // Strategic thought samples
    out << "\nSTRATEGIC THOUGHT SAMPLES:\n";
    int shown = 0;
    for (auto& pid : player_order)
        for (auto& s : players[pid].thought_samples)
            if (shown++ < 6) out << "  " << s << "\n";

    // ── Structured JSON for the web analysis dashboard ───────────────────────
    if (out_json) {
        json aj;
        aj["available"]   = true;
        aj["game"]        = game_name;
        aj["files"]       = (int)files.size();
        aj["total_games"] = total_games;
        {
            double avg = 0;
            for (int t : turns_per_game) avg += t;
            aj["avg_turns"] = turns_per_game.empty() ? 0.0 : avg / turns_per_game.size();
        }
        json jplayers = json::array();
        json jdominant = json::array();
        for (auto& pid : player_order) {
            auto& agg = players[pid];
            double win_pct = total_games > 0 ? 100.0 * agg.wins / total_games : 0;
            int attempts   = agg.turns + agg.retries;
            double retry_pct = attempts > 0 ? 100.0 * agg.retries / attempts : 0;
            json jp;
            jp["id"]       = pid;
            jp["wins"]     = agg.wins;
            jp["win_pct"]  = win_pct;
            jp["turns"]    = agg.turns;
            jp["avg_turns_per_game"] = total_games > 0 ? (double)agg.turns / total_games : 0.0;
            jp["retries"]  = agg.retries;
            jp["retry_pct"] = retry_pct;
            if (!agg.end_scores.empty()) {
                double s = 0;
                for (double v : agg.end_scores) s += v;
                jp["avg_score"] = s / agg.end_scores.size();
            }
            if (total_games >= 5 && win_pct > 60) {
                jp["dominant"] = true;
                std::ostringstream d;
                d << pid << " dominant: " << std::fixed << std::setprecision(0)
                  << win_pct << "% win rate over " << total_games << " games";
                jdominant.push_back(d.str());
            }
            // Top intent per player → strategy signal
            if (!agg.intent_counts.empty() && agg.turns > 0) {
                auto top = std::max_element(agg.intent_counts.begin(), agg.intent_counts.end(),
                    [](auto& a, auto& b){ return a.second < b.second; });
                double rate = 100.0 * top->second / agg.turns;
                if (rate >= 40) {
                    std::ostringstream d;
                    d << pid << " leans '" << top->first << "' ("
                      << std::fixed << std::setprecision(0) << rate << "% of turns)";
                    jdominant.push_back(d.str());
                }
            }
            jplayers.push_back(jp);
        }
        aj["players"]  = jplayers;
        aj["dominant"] = jdominant;

        json jintents = json::array();
        if (!cfg.intent_keywords.empty()) {
            std::set<std::string> all_intents;
            for (auto& [k, _] : cfg.intent_keywords) all_intents.insert(k);
            for (auto& intent : all_intents) {
                json rates = json::object();
                for (auto& pid : player_order) {
                    auto& agg = players[pid];
                    int cnt = agg.intent_counts.count(intent) ? agg.intent_counts.at(intent) : 0;
                    rates[pid] = agg.turns > 0 ? 100.0 * cnt / agg.turns : 0.0;
                }
                jintents.push_back({{"name", intent}, {"rates", rates}});
            }
        }
        aj["intents"] = jintents;

        json jerrors = json::array();
        for (auto& pid : player_order) {
            auto& agg = players[pid];
            if (agg.error_cat_counts.empty()) continue;
            json cats = json::object();
            for (auto& [cat, cnt] : agg.error_cat_counts) cats[cat] = cnt;
            jerrors.push_back({{"player", pid}, {"categories", cats}});
        }
        aj["error_categories"] = jerrors;

        json jthoughts = json::array();
        int tn = 0;
        for (auto& pid : player_order)
            for (auto& s : players[pid].thought_samples)
                if (tn++ < 6) jthoughts.push_back(s);
        aj["thoughts"] = jthoughts;

        *out_json = aj;
    }

    return out.str();
}

// ─── /interview command ──────────────────────────────────────────────────────

void run_interview(const std::string& topic_and_ctx, std::vector<Message>& design_hist) {
    // The trailing wait_input() calls leave processing=true on return — make
    // sure the "thinking" spinner is cleared on every exit path.
    struct ProcReset {
        ~ProcReset() { if (g_web_mode) g_web.processing = false; }
    } proc_reset;

    // Split topic from optional context (set by start_interview tool)
    std::string topic = topic_and_ctx;
    std::string extra_ctx;
    auto nl = topic.find('\n');
    if (nl != std::string::npos) { extra_ctx = topic.substr(nl + 1); topic = topic.substr(0, nl); }
    if (topic.empty()) topic = "concept";

    struct TopicCfg { std::string label, gen_prompt, synth_prompt; };
    std::map<std::string, TopicCfg> topics = {
        {"concept", {
            "Game Concept",
            "You are a board game design expert conducting a discovery interview. "
            "Generate exactly 6 focused questions to uncover: core theme/setting, target audience, "
            "number of players, session length, desired feel (tense/relaxing/social/competitive), "
            "and one key mechanic the designer has in mind. "
            "Return ONLY a JSON array of 6 question strings. No commentary.",
            "Synthesize these Q&A pairs into a concise design brief (150-200 words). "
            "Include: working title if implied, concept, players, length, feel, core mechanic direction. "
            "End with 2-3 specific next steps for implementation."
        }},
        {"mechanic", {
            "Mechanic Deep-Dive",
            "You are a board game design expert. The designer wants to explore a specific mechanic. "
            "Generate exactly 6 questions probing: what triggers it, what choices it creates, "
            "what information players need, how it interacts with other systems, "
            "the failure mode if exploited, and a real game that does something similar. "
            "Return ONLY a JSON array of 6 question strings. No commentary.",
            "Synthesize these answers into a mechanic specification (150-200 words): "
            "name, trigger condition, player decisions, interaction points, risks, reference games."
        }},
        {"balance", {
            "Balance Goals",
            "You are a board game balance expert. Generate exactly 5 questions to understand "
            "what 'balanced' means for this game: acceptable win-rate spread, "
            "strategy diversity requirements, catch-up mechanic preferences, "
            "first-player-advantage tolerance, and how they will know when it's balanced. "
            "Return ONLY a JSON array of 5 question strings. No commentary.",
            "Synthesize into a balance target specification (100-150 words): "
            "acceptable win rate range, diversity requirements, catch-up preference, "
            "and measurable success criteria for simulation."
        }},
        {"feeling", {
            "Player Experience",
            "You are a board game designer focused on player experience. Generate exactly 6 questions "
            "about: peak emotional moment desired, what players talk about after the game, "
            "how long the tension should last, acceptable downtime per player, "
            "desired complexity ceiling, and a published game that has the right feel. "
            "Return ONLY a JSON array of 6 question strings. No commentary.",
            "Synthesize into a player-experience brief (150-200 words): "
            "emotional arc, interaction level, complexity target, pacing, and reference games."
        }}
    };

    auto& tcfg = topics.count(topic) ? topics[topic] : topics["concept"];
    say(Agent::MECHANIC, "Starting **" + tcfg.label + "** interview. Answer each question — I'll synthesize a design brief at the end.\n"
                         "Type /stop at any time to cancel.");

    // Step 1: generate questions
    std::string ctx_note = extra_ctx.empty() ? "" : "\nContext already known: " + extra_ctx;
    std::string q_json;
    try {
        q_json = llm_call(g_cfg.design_provider, g_cfg.design_model,
                          tcfg.gen_prompt + designer_profile_block(), {}, ctx_note + " Generate questions now.");
    } catch (const std::exception& e) {
        nc_err("[INTERVIEW] Failed to generate questions: " + std::string(e.what()) + "\n"); return;
    }

    // Parse questions — try JSON array, fall back to line split
    std::vector<std::string> questions;
    try {
        auto a = q_json.find('['), b = q_json.rfind(']');
        if (a != std::string::npos && b != std::string::npos && b > a) {
            json arr = json::parse(q_json.substr(a, b - a + 1));
            if (arr.is_array()) for (const auto& q : arr) if (q.is_string()) questions.push_back(q.get<std::string>());
        }
    } catch (...) {}
    if (questions.empty()) {
        std::istringstream ss(q_json); std::string line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line[0]==' '||line[0]=='-'||line[0]=='.'||line[0]==')'||(line[0]>='0'&&line[0]<='9')))
                line = line.substr(1);
            if (line.size() > 10) questions.push_back(line);
        }
    }
    if (questions.empty()) { nc_err("[INTERVIEW] Could not parse questions.\n"); return; }

    // Step 2: ask questions one by one
    std::string qa_pairs;
    int n = (int)questions.size();
    for (int i = 0; i < n; ++i) {
        std::string label = "(" + std::to_string(i+1) + "/" + std::to_string(n) + ") " + questions[i];
        std::string answer;
        if (g_web_mode) {
            answer = g_web.wait_input(label);
        } else {
            nc_out("\n" + C::B + C::CYN + "[MECHANIC] " + C::R + label + "\n> ");
            std::getline(std::cin, answer);
        }
        if (answer == "/stop" || answer == "/quit" || answer == "q") {
            nc_out(C::GRY + "[INTERVIEW] Cancelled.\n" + C::R); return;
        }
        qa_pairs += "Q: " + questions[i] + "\nA: " + answer + "\n\n";
    }

    // Step 3: synthesize
    if (g_web_mode) g_web.processing = true;
    nc_out(C::GRY + "[MECHANIC] Synthesizing...\n" + C::R);
    std::string brief;
    try {
        brief = llm_call(g_cfg.design_provider, g_cfg.design_model,
                         tcfg.synth_prompt + designer_profile_block(), {}, qa_pairs);
    } catch (const std::exception& e) {
        if (g_web_mode) g_web.processing = false;
        nc_err("[INTERVIEW] Synthesis failed: " + std::string(e.what()) + "\n"); return;
    }
    if (g_web_mode) g_web.processing = false;

    say(Agent::MECHANIC, brief);

    // Step 4: add to design history
    design_hist.push_back({"user",      "[INTERVIEW/" + topic + "]\n" + qa_pairs, ""});
    design_hist.push_back({"assistant", brief, ""});
    save_design_history(design_hist);

    // Step 5: offer to save as design_brief.md
    std::string save_ans;
    if (g_web_mode) {
        save_ans = g_web.wait_input("Save design brief to design_brief.md? (y/n)");
    } else {
        nc_out(C::GRY + "\nSave as design_brief.md? (y/n): " + C::R);
        std::getline(std::cin, save_ans);
    }
    if (!save_ans.empty() && (save_ans[0] == 'y' || save_ans[0] == 'Y')) {
        std::ofstream f("design_brief.md");
        if (f.is_open()) {
            f << "# Design Brief — " + tcfg.label + "\n\n";
            f << "## Interview Q&A\n\n" + qa_pairs;
            f << "## Synthesis\n\n" + brief + "\n";
            nc_out(C::GRN + "Saved → design_brief.md\n" + C::R);
        } else {
            nc_err("Could not write design_brief.md\n");
        }
    }
}

// ─── /analyze command ────────────────────────────────────────────────────────

void run_analyze(const std::vector<std::string>& files_raw,
                 std::vector<Message>& design_hist) {
    auto files = resolve_files(files_raw);
    if (files.empty()) { nc_err("No session files found.\n"); return; }

    // Check files exist
    std::vector<std::string> valid;
    for (auto& f : files)
        if (fs::exists(f)) valid.push_back(f);
        else nc_err("[WARN] Not found: " + f + "\n");
    if (valid.empty()) { nc_err("[ERROR] No valid session files.\n"); return; }

    // Load analysis config from script in first file's header
    std::string script_name, game_name;
    {
        std::ifstream hdr(valid[0]);
        std::string line;
        while (std::getline(hdr, line)) {
            if (line.find("\"type\":\"header\"") != std::string::npos) {
                try {
                    auto j = json::parse(line);
                    script_name = j.value("script", "");
                    // Try to get game name from get_game_info (via Lua)
                } catch (...) {}
                break;
            }
        }
    }

    AnalysisConfig cfg;
    std::string script_path = g_cfg.scripts_path + script_name;
    if (!script_name.empty() && fs::exists(script_path)) {
        cfg = load_analysis_config(script_path);
        // Also get game name from Lua
        try {
            sol::state lua;
            lua.open_libraries(sol::lib::base, sol::lib::package, sol::lib::string, sol::lib::table, sol::lib::math);
            std::string dir = script_path.substr(0, script_path.rfind('/') + 1);
            try { lua["package"]["path"] = dir + "lib/?.lua;" + lua["package"]["path"].get<std::string>(); } catch (...) {}
            lua.set_function("print", [](sol::variadic_args) {});
            lua.script_file(script_path);
            sol::protected_function ggi = lua["get_game_info"];
            if (ggi.valid()) {
                auto r = ggi();
                if (r.valid()) {
                    sol::table t = r;
                    game_name = t.get_or<std::string>("name", script_name);
                }
            }
        } catch (...) {}
    }
    if (game_name.empty()) game_name = script_name.empty() ? "Unknown Game" : script_name;

    nc_out(C::GRY + "  [analyze] " + std::to_string(valid.size()) + " file(s) | game: "
           + game_name + (cfg.available ? " | config: OK" : " | config: generic") + "\n" + C::R);

    json analysis_json;
    std::string summary = build_analysis_summary(valid, cfg, game_name, &analysis_json);
    nc_out(summary + "\n");

    // Push structured data to the web analysis dashboard
    if (g_web_mode) {
        g_web.set_analysis(analysis_json.dump());
        nc_out(C::GRY + "  [analyze] dashboard updated → ANALYSIS panel\n" + C::R);
    }

    // BALANCE
    say(Agent::BALANCE, C::GRY + "Analyzing..." + C::R);
    auto th_b = trim_history(design_hist, 4);
    std::string balance_reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                         PROMPT_BALANCE, th_b, summary);
    say(Agent::BALANCE, balance_reply);

    // PLAYTESTER — gets summary + a few strategic thought excerpts (already in summary)
    say(Agent::PLAYTESTER, C::GRY + "Reading game flow..." + C::R);
    auto th_p = trim_history(design_hist, 4);
    std::string play_reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                      PROMPT_PLAYTESTER, th_p, summary);
    say(Agent::PLAYTESTER, play_reply);

    design_hist.push_back({"user", "Analyze: " + valid[0] + (valid.size() > 1 ? " +" + std::to_string(valid.size()-1) + " more" : ""), ""});
    design_hist.push_back({"assistant", "[BALANCE]\n" + balance_reply + "\n[PLAYTESTER]\n" + play_reply, ""});
}

// ─── Guided design pipeline (/design) ────────────────────────────────────────
// concept → mechanics → prototype → simulate → analyze.
// Runs phases sequentially; each phase ends with a confirmation gate
// (y = continue, n = pause, skip = jump over the next phase).
// `simulate` launches the batch in background and pauses the pipeline;
// `analyze` refuses to run while the sim is still in progress.

static std::string design_phase_list() {
    std::string s;
    for (int i = 0; i < DESIGN_NPHASES; ++i) {
        if (i) s += " → ";
        if (g_design_flow.active && i == g_design_flow.phase) s += "[" + std::string(DESIGN_PHASES[i]) + "]";
        else s += DESIGN_PHASES[i];
    }
    return s;
}

// Most recently modified .lua in scripts_path — used when CODER created a
// script during the prototype phase but active_script wasn't set.
static std::string newest_script() {
    std::string best;
    fs::file_time_type best_t{};
    try {
        for (auto& e : fs::directory_iterator(g_cfg.scripts_path)) {
            if (!e.is_regular_file() || e.path().extension() != ".lua") continue;
            if (best.empty() || e.last_write_time() > best_t) {
                best   = e.path().filename().string();
                best_t = e.last_write_time();
            }
        }
    } catch (...) {}
    return best;
}

// Generate the player-facing rulebook (Markdown) for the active script.
// MECHANIC writes it; the Lua implementation is the source of truth, the GDD
// (when a design pipeline ran) provides intent and flavor.
// Saves <script_base>_rules.md in the project folder and opens it in the
// document panel. Returns the file path, or "" on failure.
static std::string generate_rulebook(std::vector<Message>& design_hist) {
    if (g_cfg.active_script.empty()) {
        nc_err("[RULES] No active script — /load one or run /design first.\n");
        return "";
    }
    std::string script_path = g_cfg.scripts_path + g_cfg.active_script;
    std::string code = read_text_file(script_path, 80 * 1024);
    if (code.empty()) {
        nc_err("[RULES] Cannot read " + script_path + "\n");
        return "";
    }

    std::string prompt =
        "Write the complete player-facing RULEBOOK for this board game, in Markdown.\n"
        "Sections, in order: Title & Overview, Objective, Components, Setup, "
        "Turn Structure (core loop), Actions in Detail, Scoring, Game End & Winner, "
        "Edge Cases & Clarifications, Quick Reference.\n"
        "SOURCE OF TRUTH: the Lua implementation below — describe the rules AS CODED "
        "(exact costs, limits, dice values, triggers). The design document, when present, "
        "gives intent and flavor only; where they disagree, the code wins.\n"
        "Audience: players, not programmers. No code, no Lua references, no TODOs.\n"
        "Write in the same language as the design document (or the script's own player-facing text).\n";
    if (!g_design_flow.gdd.empty())
        prompt += "\n=== DESIGN DOCUMENT ===\n" + g_design_flow.gdd + "\n";
    prompt += "\n=== LUA IMPLEMENTATION (authoritative) ===\n```lua\n" + code + "\n```";

    nc_out(C::GRY + agent_tag(Agent::MECHANIC) + " writing rulebook..." + C::R + "\n");
    std::string rules = llm_call(g_cfg.design_provider, g_cfg.design_model,
                                 PROMPT_MECHANIC + designer_profile_block(),
                                 trim_history(design_hist, 4), prompt);
    if (rules.empty() || rules.rfind("[ERROR]", 0) == 0) {
        nc_err("[RULES] Rulebook generation failed" + (rules.empty() ? "" : ": " + rules) + "\n");
        return "";
    }
    // Strip accidental fences wrapping the whole document
    if (rules.rfind("```", 0) == 0) {
        auto nl   = rules.find('\n');
        auto last = rules.rfind("```");
        if (nl != std::string::npos && last != std::string::npos && last > nl)
            rules = rules.substr(nl + 1, last - nl - 1);
    }

    std::string base = g_cfg.active_script;
    if (base.size() > 4) base = base.substr(0, base.size() - 4); // strip .lua
    std::string fname = base + "_rules.md";
    std::ofstream f(fname);
    if (!f) { nc_err("[RULES] Cannot write " + fname + "\n"); return ""; }
    f << rules;
    f.close();

    say(Agent::MECHANIC, "Rulebook saved → `" + fname + "`");
    design_hist.push_back({"user", "[RULEBOOK] " + g_cfg.active_script, "user"});
    design_hist.push_back({"assistant", rules, agent_name(Agent::MECHANIC)});
    save_design_history(design_hist);

    // Open in the document panel so the user can read it immediately
    if (g_web_mode) {
        g_web.set_title(fname);
        g_web.set_board_renderer("(raw) => renderMarkdown(raw)");
        g_web.set_board(rules);
        g_web.game_doc_mode = true;
        g_web.game_visible  = true;
        g_web.set_doc_path(fname);
    }
    return fname;
}

void run_design_pipeline(std::vector<Message>& design_hist) {
    struct ProcReset { ~ProcReset() { if (g_web_mode) g_web.processing = false; } } proc_reset;
    if (g_web_mode) g_web.processing = true;

    auto ask = [&](const std::string& q) -> std::string {
        if (g_web_mode) return g_web.wait_input(q);
        nc_out(q + "\n> ");
        std::string a; std::getline(std::cin, a); return a;
    };
    auto commit = [&](const std::string& phase, const std::string& reply, Agent agent) {
        design_hist.push_back({"user", "[DESIGN/" + phase + "]", "user"});
        design_hist.push_back({"assistant", reply, agent_name(agent)});
        save_design_history(design_hist);
    };

    if (!g_design_flow.active) {
        // A finished pipeline keeps its GDD — never silently restart from scratch.
        if (g_design_flow.completed) {
            std::string ans = ask("The design pipeline already completed for this game. "
                                  "Start a NEW design from scratch? (y/n)");
            if (!(ans == "y" || ans == "Y" || ans == "yes" || ans == "si" || ans == "s")) {
                say(Agent::ORCHESTRATOR,
                    "Keeping the completed design. Iterate with @mechanic / @coder, "
                    "regenerate the rulebook with /rules, or /design reset to wipe and restart.");
                return;
            }
        }
        g_design_flow = DesignFlow{};
        g_design_flow.active = true;
        say(Agent::ORCHESTRATOR,
            "Guided design pipeline started: " + design_phase_list() + "\n"
            "Commands: /design (resume) | /design skip | /design status | /design reset");
    }

    while (g_design_flow.active && g_design_flow.phase < DESIGN_NPHASES) {
        std::string phase = DESIGN_PHASES[g_design_flow.phase];
        say(Agent::ORCHESTRATOR, "── DESIGN PHASE " + std::to_string(g_design_flow.phase + 1)
            + "/" + std::to_string(DESIGN_NPHASES) + ": " + phase + " ──");

        if (phase == "concept") {
            // MECHANIC interviews the user, then synthesizes a GDD summary
            std::string q_json = llm_call(g_cfg.design_provider, g_cfg.design_model,
                PROMPT_MECHANIC + designer_profile_block(), {},
                "Generate exactly 5 short discovery questions for a brand-new board game concept, "
                "covering: theme/setting, player count, session length, desired feel, and the one "
                "mechanic the designer already has in mind. "
                "Return ONLY a JSON array of 5 question strings. No commentary.");
            std::vector<std::string> questions;
            try {
                auto a = q_json.find('['), b = q_json.rfind(']');
                if (a != std::string::npos && b != std::string::npos && b > a) {
                    json arr = json::parse(q_json.substr(a, b - a + 1));
                    if (arr.is_array())
                        for (const auto& q : arr)
                            if (q.is_string()) questions.push_back(q.get<std::string>());
                }
            } catch (...) {}
            if (questions.empty()) {
                nc_err("[DESIGN] Could not generate interview questions (LLM error). "
                       "Run /design to retry.\n");
                return;
            }
            std::string qa;
            for (size_t i = 0; i < questions.size(); ++i) {
                std::string ans = ask("(" + std::to_string(i+1) + "/" + std::to_string(questions.size())
                                      + ") " + questions[i]);
                if (ans == "/stop" || ans == "/quit") {
                    say(Agent::ORCHESTRATOR, "Design pipeline paused. Resume with /design.");
                    return;
                }
                qa += "Q: " + questions[i] + "\nA: " + ans + "\n\n";
            }
            if (g_web_mode) g_web.processing = true;
            std::string brief = llm_call(g_cfg.design_provider, g_cfg.design_model,
                PROMPT_MECHANIC + designer_profile_block(), {},
                "Synthesize these interview answers into a concise GDD summary (max 250 words): "
                "working title, concept, players, length, target feel, core mechanic direction.\n\n" + qa);
            if (brief.empty() || brief.rfind("[ERROR]", 0) == 0) {
                nc_err("[DESIGN] GDD synthesis failed. Run /design to retry.\n");
                return;
            }
            g_design_flow.gdd = "## Concept\n" + brief;
            say(Agent::MECHANIC, brief);
            commit("concept", brief, Agent::MECHANIC);

        } else if (phase == "mechanics") {
            std::string prompt =
                "Game design document so far:\n" + g_design_flow.gdd + "\n\n"
                "Propose the CORE LOOP and exactly 3 key mechanics for this game. "
                "Use your frameworks: state the loop (acquire → build → score → reset variant), "
                "trace each mechanic through MDA, and note economy sources/sinks. "
                "Max 300 words, implementable by the CODER agent.";
            std::string reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                PROMPT_MECHANIC + designer_profile_block(),
                trim_history(design_hist, 6), prompt);
            if (reply.empty() || reply.rfind("[ERROR]", 0) == 0) {
                nc_err("[DESIGN] Mechanics proposal failed. Run /design to retry.\n");
                return;
            }
            g_design_flow.gdd += "\n\n## Core loop & mechanics\n" + reply;
            say(Agent::MECHANIC, reply);
            commit("mechanics", reply, Agent::MECHANIC);

        } else if (phase == "prototype") {
            std::string task =
                "Create a complete NEW MeepleMind Lua game script implementing this design document. "
                "Include ALL mandatory interface functions plus get_display_state, get_active_player "
                "and get_display_panels. Validate with validate_script before finishing.\n\n"
                "=== DESIGN DOCUMENT ===\n" + g_design_flow.gdd;
            std::string coder_prompt = build_coder_prompt(task, /*is_modification=*/false);
            nc_out(C::GRY + agent_tag(Agent::CODER) + " building prototype..." + C::R + "\n");
            std::string reply = coder_llm_call(trim_history(design_hist, 6), coder_prompt);
            say(Agent::CODER, reply);
            commit("prototype", reply, Agent::CODER);
            // CODER's write_file doesn't set active_script — pick up the newest script
            if (g_cfg.active_script.empty()) {
                std::string ns = newest_script();
                if (!ns.empty()) {
                    g_cfg.active_script = ns;
                    save_settings();
                    nc_out(C::GRY + "  [design] active script → " + ns + "\n" + C::R);
                }
            }

        } else if (phase == "simulate") {
            if (g_cfg.active_script.empty()) g_cfg.active_script = newest_script();
            if (g_cfg.active_script.empty()) {
                nc_err("[DESIGN] No script to simulate — prototype phase produced nothing. "
                       "/design skip to jump past, or rerun /design.\n");
                return; // do not advance
            }
            if (g_cfg.ai_profiles.empty()) {
                nc_err("[DESIGN] No AI profiles configured for sim players.\n"
                       "Add one (e.g. /profile add gemini openrouter google/gemini-2.0-flash-exp), "
                       "then run /design to continue.\n");
                return; // do not advance
            }
            if (g_sim.is_running()) {
                say(Agent::SIM_DIRECTOR, "A simulation is already running — run /design when it finishes.");
                return;
            }
            // Auto-select profiles: first two, or mirror match with the first
            // (mirror match still measures first-player advantage).
            SimConfig cfg;
            cfg.script    = g_cfg.active_script;
            cfg.num_games = 10;
            const AiProfile& a1 = g_cfg.ai_profiles[0];
            const AiProfile& a2 = g_cfg.ai_profiles.size() > 1 ? g_cfg.ai_profiles[1]
                                                               : g_cfg.ai_profiles[0];
            for (int i = 0; i < 2; ++i) {
                const AiProfile& ap = (i == 0) ? a1 : a2;
                PlayerCfg pc;
                pc.id       = "p" + std::to_string(i + 1);
                pc.provider = str_to_provider(ap.provider);
                pc.model    = ap.model;
                pc.url      = ap.url;
                cfg.players.push_back(pc);
            }
            say(Agent::SIM_DIRECTOR, "Launching 10-game batch: " + cfg.script
                + "  p1:" + a1.name + "  p2:" + a2.name
                + (g_cfg.ai_profiles.size() < 2 ? "  (mirror match — add a 2nd profile for cross-model testing)" : ""));
            run_simulation(cfg); // batch → background thread
            g_design_flow.phase++; // advance now; analyze gate checks sim completion
            say(Agent::ORCHESTRATOR,
                "Simulation running in background (sim_status to check). "
                "Run /design when it completes to analyze.");
            return; // pipeline pauses while sim runs

        } else if (phase == "analyze") {
            if (g_sim.is_running()) {
                say(Agent::ORCHESTRATOR, "Simulation still running ("
                    + std::to_string(g_sim.games_done.load()) + "/"
                    + std::to_string(g_sim.games_total.load())
                    + " games). Run /design again when it finishes.");
                return; // do not advance
            }
            if (g_last_session_file.empty() || !fs::exists(g_last_session_file)) {
                nc_err("[DESIGN] No session log found — run the simulate phase first "
                       "(/design reset to start over).\n");
                return;
            }
            run_analyze({g_last_session_file}, design_hist); // BALANCE + PLAYTESTER joint report
            // falls through to the confirmation gate → rulebook phase

        } else if (phase == "rulebook") {
            std::string fname = generate_rulebook(design_hist);
            if (fname.empty()) {
                nc_err("[DESIGN] Rulebook generation failed — run /design to retry, "
                       "or /design skip to finish without it.\n");
                return; // do not advance
            }
            say(Agent::ORCHESTRATOR,
                "🏁 Design pipeline complete: concept → mechanics → prototype → simulate → analyze → rulebook.\n"
                "Rulebook: " + fname + " (open in the right panel).\n"
                "Iterate with @mechanic / @coder, re-test with /sim, regenerate rules with /rules.");
            g_design_flow.active    = false;
            g_design_flow.completed = true; // keep gdd for /rules and iteration
            return;
        }

        // ── Confirmation gate before the next phase ──────────────────────────
        g_design_flow.phase++;
        if (g_design_flow.phase >= DESIGN_NPHASES) break;
        std::string next = DESIGN_PHASES[g_design_flow.phase];
        std::string ans = ask("Phase '" + phase + "' complete. Continue to '" + next
                              + "'? (y = continue, n = pause, skip = skip '" + next + "')");
        if (ans == "skip") {
            say(Agent::ORCHESTRATOR, "Skipping phase '" + next + "'.");
            g_design_flow.phase++;
            if (g_design_flow.phase >= DESIGN_NPHASES) break;
            continue;
        }
        if (!(ans == "y" || ans == "Y" || ans == "yes" || ans == "si" || ans == "s" || ans.empty())) {
            say(Agent::ORCHESTRATOR, "Design pipeline paused at '" + next + "'. Resume with /design.");
            return;
        }
        if (g_web_mode) g_web.processing = true; // back to thinking for next phase
    }

    if (g_design_flow.active) { // reached only by skipping the last phase
        say(Agent::ORCHESTRATOR, "Design pipeline finished all phases.");
        g_design_flow.active    = false;
        g_design_flow.completed = true;
    }
}

// ─── Main REPL ───────────────────────────────────────────────────────────────

void print_settings() {
    std::string s = "\n" + C::B + "Design LLM (main brain):\n" + C::R;
    s += "  provider  : " + provider_to_str(g_cfg.design_provider) + "\n";
    s += "  model     : " + g_cfg.design_model + "\n";
    s += "  scripts_path    : " + g_cfg.scripts_path + "\n";
    s += "  sessions_path   : " + g_cfg.sessions_path + "\n";
    s += "  active_script   : " + (g_cfg.active_script.empty() ? std::string("(none)") : g_cfg.active_script) + "\n";
    s += "  debug_log       : " + std::string(g_debug ? "ON → " + g_debug_path : "off") + "\n";
    s += "\n" + C::B + "API credentials" + C::GRY + " (for /set — used by design LLM and sim players):\n" + C::R;
    s += "  ollama_url      : " + ollama_baseUrl + "\n";
    s += "  ollama_model    : " + ollama_model   + "\n";
    s += "  or_key          : " + (openrouter_api_key.empty() ? C::YLW + "(not set)" + C::R : C::GRN + "***set***" + C::R) + "\n";
    s += "  or_model        : " + openrouter_model + "\n";
    s += "  claude_key      : " + (claude_api_key.empty()     ? C::YLW + "(not set)" + C::R : C::GRN + "***set***" + C::R) + "\n";
    s += "  claude_model    : " + claude_model   + "\n";
    s += "  gemini_key      : " + (gemini_key.empty()         ? C::YLW + "(not set)" + C::R : C::GRN + "***set***" + C::R) + "\n";
    s += "  gemini_model    : " + gemini_model   + "\n";
    s += "  openai_key      : " + (openai_api_key.empty()     ? C::YLW + "(not set)" + C::R : C::GRN + "***set***" + C::R) + "\n";
    s += "  openai_model    : " + openai_model   + "\n";
    s += "  openai_url      : " + openai_baseUrl + "\n";
    s += "\n" + C::B + "AI profiles for game players:\n" + C::R;
    if (g_cfg.ai_profiles.empty()) {
        s += C::GRY + "  (none) — add with: /profile add <name> <provider> <model> [url]\n" + C::R;
        s += C::GRY + "  Ollama with custom URL: /profile add mypc ollama llama3.2 http://192.168.1.5:11434\n" + C::R;
    } else {
        for (auto& p : g_cfg.ai_profiles) {
            s += "  " + C::GRN + p.name + C::R + "  →  " + p.provider + " / " + p.model;
            if (!p.url.empty()) s += "  " + C::GRY + "[" + p.url + "]" + C::R;
            s += "\n";
        }
    }
    s += "\n";
    nc_out(s);
}


static int edit_distance(const std::string& a, const std::string& b) {
    int m = (int)a.size(), n = (int)b.size();
    std::vector<std::vector<int>> dp(m + 1, std::vector<int>(n + 1));
    for (int i = 0; i <= m; i++) dp[i][0] = i;
    for (int j = 0; j <= n; j++) dp[0][j] = j;
    for (int i = 1; i <= m; i++)
        for (int j = 1; j <= n; j++)
            dp[i][j] = (a[i-1] == b[j-1]) ? dp[i-1][j-1]
                       : 1 + std::min({dp[i-1][j], dp[i][j-1], dp[i-1][j-1]});
    return dp[m][n];
}

// ── Designer profile (global, shared across all projects) ────────────────────

static std::string g_designer_profile; // loaded at startup, injected into prompts

static std::string designer_profile_path() {
    const char* home = getenv("HOME");
    if (!home) home = "";
#ifdef __APPLE__
    return std::string(home) + "/Library/Application Support/MeepleMind/designer_profile.json";
#else
    return std::string(home) + "/.local/share/meeple/designer_profile.json";
#endif
}

// Returns formatted block for injection into system prompts.
std::string designer_profile_block() {
    if (g_designer_profile.empty()) return "";
    return "\n\n[DESIGNER PROFILE — always remember these facts about this user]\n"
           + g_designer_profile + "\n";
}

void load_designer_profile() {
    std::ifstream f(designer_profile_path());
    if (!f.is_open()) return;
    try {
        json j = json::parse(f);
        if (!j.is_array()) return;
        std::string out;
        for (const auto& note : j)
            if (note.is_string()) out += "- " + note.get<std::string>() + "\n";
        g_designer_profile = out;
    } catch (...) {}
}

// Appends a note (LLM-detected preference) to the profile.
bool add_designer_note(const std::string& note) {
    if (note.empty()) return false;
    std::string path = designer_profile_path();
    fs::create_directories(fs::path(path).parent_path());
    json arr = json::array();
    { std::ifstream f(path); if (f.is_open()) try { arr = json::parse(f); } catch (...) { arr = json::array(); } }
    if (!arr.is_array()) arr = json::array();
    // Avoid duplicates (simple substring check)
    std::string note_lo = note; std::transform(note_lo.begin(), note_lo.end(), note_lo.begin(), ::tolower);
    for (const auto& n : arr) {
        if (!n.is_string()) continue;
        std::string ex = n.get<std::string>();
        std::transform(ex.begin(), ex.end(), ex.begin(), ::tolower);
        if (ex == note_lo) return false; // already present
    }
    arr.push_back(note);
    std::ofstream fw(path); if (!fw.is_open()) return false;
    fw << arr.dump(2);
    // Refresh in-memory string
    std::string out; for (const auto& n : arr) if (n.is_string()) out += "- " + n.get<std::string>() + "\n";
    g_designer_profile = out;
    return true;
}

bool remove_designer_note(int idx_1based) {
    std::string path = designer_profile_path();
    std::ifstream f(path); if (!f.is_open()) return false;
    json arr; try { arr = json::parse(f); } catch (...) { return false; }
    if (!arr.is_array() || idx_1based < 1 || idx_1based > (int)arr.size()) return false;
    arr.erase(arr.begin() + (idx_1based - 1));
    std::ofstream fw(path); if (!fw.is_open()) return false;
    fw << arr.dump(2);
    std::string out; for (const auto& n : arr) if (n.is_string()) out += "- " + n.get<std::string>() + "\n";
    g_designer_profile = out;
    return true;
}

void clear_designer_profile() {
    fs::remove(designer_profile_path());
    g_designer_profile.clear();
}

json get_designer_profile_json() {
    std::string path = designer_profile_path();
    std::ifstream f(path);
    if (!f.is_open()) return json::array();
    try { json j = json::parse(f); return j.is_array() ? j : json::array(); } catch (...) { return json::array(); }
}

// ── Design history persistence ────────────────────────────────────────────────
static const std::string HIST_FILE = "design_history.json";
static const int HIST_SAVE_KEEP   = 200; // max messages kept on disk
static const int HIST_AUTO_COMPACT = 80; // auto-compact threshold (messages)

void save_design_history(const std::vector<Message>& h) {
    if (h.empty()) { fs::remove(HIST_FILE); return; }
    auto keep = (int)h.size() > HIST_SAVE_KEEP
                ? std::vector<Message>(h.end() - HIST_SAVE_KEEP, h.end()) : h;
    json arr = json::array();
    for (const auto& m : keep)
        arr.push_back({{"role", m.role}, {"content", m.content}, {"agent", m.player_id}});
    std::ofstream f(HIST_FILE);
    if (f.is_open()) f << arr.dump(2);
}

int load_design_history(std::vector<Message>& h) {
    std::ifstream f(HIST_FILE);
    if (!f.is_open()) return 0;
    try {
        json arr = json::parse(f);
        if (!arr.is_array()) return 0;
        for (const auto& j : arr)
            h.push_back({j.value("role","user"), j.value("content",""), j.value("agent","")});
        return (int)h.size();
    } catch (...) { return 0; }
}

// Compact: send history to LLM, get summary, replace history with it.
// Returns true on success.
bool compact_design_history(std::vector<Message>& h) {
    if (h.size() < 4) return false;
    std::string dump;
    for (const auto& m : h) {
        if (m.role == "system") continue;
        dump += (m.role == "user" ? "USER: " : "ASSISTANT: ");
        dump += m.content.substr(0, 600);
        if (m.content.size() > 600) dump += "…";
        dump += "\n";
    }
    std::string sys = "You are a board game design assistant. Summarize the following design conversation "
                      "into a single compact context block (max 400 words). Include: game name and concept, "
                      "current mechanics, active Lua script name, key design decisions made, open questions, "
                      "last simulation results if any. Write in first-person plural (\"We decided...\"). "
                      "Output only the summary — no commentary.";
    std::string summary;
    try {
        summary = llm_call(g_cfg.design_provider, g_cfg.design_model, sys, {}, dump);
    } catch (...) { return false; }
    if (summary.empty()) return false;
    h.clear();
    h.push_back({"user",      "[CONVERSATION SUMMARY — previous session compacted]\n" + summary, ""});
    h.push_back({"assistant", "Understood — I have the full context of our previous work. Ready to continue.", ""});
    save_design_history(h);
    return true;
}

int main(int argc, char* argv[]) {
    // Wire llm_query.h tool loop logging to our dlog
    g_llm_log = [](const std::string& cat, const std::string& msg) { dlog(cat, msg); };

    // Store binary directory for Lua lib path chain
    if (argc > 0) {
        fs::path bp = fs::weakly_canonical(fs::path(argv[0])).parent_path();
        g_binary_dir = bp.string();
        if (!g_binary_dir.empty() && g_binary_dir.back() != '/') g_binary_dir += '/';
    }

    load_settings();

    // ── CLI parsing ──────────────────────────────────────────────────────────
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return (i+1 < argc) ? argv[++i] : ""; };

        if      (a == "--help"   || a == "-h")  { /* print after banner */ }
        else if (a == "--provider")  {
            std::string p = next();
            g_cfg.design_provider = str_to_provider(p);
        }
        else if (a == "--model")     { ollama_model          = next(); g_cfg.design_model = ollama_model; }
        else if (a == "--url")       { ollama_baseUrl        = next(); }
        else if (a == "--g-key")     { gemini_key            = next(); }
        else if (a == "--g-model")   { gemini_model          = next(); }
        else if (a == "--oai-key")   { openai_api_key        = next(); }
        else if (a == "--oai-model") { openai_model          = next(); }
        else if (a == "--claude-key"){ claude_api_key        = next(); }
        else if (a == "--claude-model") { claude_model       = next(); }
        else if (a == "--or-key")    { openrouter_api_key    = next(); }
        else if (a == "--or-model")  { openrouter_model      = next(); g_cfg.design_model = openrouter_model; }
        else if (a == "--path")      { g_cfg.scripts_path    = next(); }
        else if (a == "--sessions")  { g_cfg.sessions_path   = next(); }
        else if (a == "--script")    { g_cfg.active_script   = next(); }
        else if (a == "--ref")       { g_cfg.ref_path        = next(); }
        else if (a == "--no-web")    { g_web_mode = false; }
        else if (a == "--port")      { try { g_web_port = std::stoi(next()); } catch (...) {} }
        else {
            std::cerr << "Unknown argument: " << a << "\n";
            return 1;
        }
    }

    // Ensure paths end with /
    auto ensure_slash = [](std::string& p) {
        if (!p.empty() && p.back() != '/') p += '/';
    };
    ensure_slash(g_cfg.scripts_path);
    ensure_slash(g_cfg.sessions_path);

    // Auto-detect if running from build/ subdirectory (../scripts/ exists → use that)
    if (!fs::exists(g_cfg.scripts_path) && fs::exists("../" + g_cfg.scripts_path)) {
        g_cfg.scripts_path  = "../" + g_cfg.scripts_path;
        g_cfg.sessions_path = "../" + g_cfg.sessions_path;
    }

    // Knowledge path: search chain (cwd → next to binary → platform data dir)
    if (!fs::exists(g_cfg.knowledge_path)) {
        std::string bin_dir;
        if (argc > 0) {
            fs::path bp = fs::path(argv[0]).parent_path();
            bin_dir = bp.string();
            if (!bin_dir.empty() && bin_dir.back() != '/') bin_dir += '/';
        }
        std::vector<std::string> kb_candidates = {
            bin_dir + "../knowledge/boardgame_knowledge.jsonl",
            bin_dir + "knowledge/boardgame_knowledge.jsonl",
#ifdef __APPLE__
            std::string(getenv("HOME") ? getenv("HOME") : "") + "/Library/Application Support/MeepleMind/knowledge/boardgame_knowledge.jsonl",
#else
            std::string(getenv("HOME") ? getenv("HOME") : "") + "/.local/share/meeple/knowledge/boardgame_knowledge.jsonl",
#endif
        };
        for (const auto& c : kb_candidates)
            if (fs::exists(c)) { g_cfg.knowledge_path = c; break; }
    }

    // Ensure session dir exists
    fs::create_directories(g_cfg.sessions_path);

    curl_global_init(CURL_GLOBAL_ALL);

    // Show help if requested (before ncurses init so it prints to stdout cleanly)
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--help" || std::string(argv[i]) == "-h") {
            print_banner(); print_help(); return 0;
        }

    std::vector<Message> design_hist;
    std::string input;

    // Load global designer profile (persisted across all projects)
    load_designer_profile();

    // Restore previous session history (if design_history.json exists in cwd)
    load_design_history(design_hist);

    // Detect project materials in cwd — suggest /init if first session and files found
    std::string init_suggestion;
    if (design_hist.empty()) {
        static const std::vector<std::string> init_exts = {
            ".txt", ".md", ".pdf", ".docx", ".pptx", ".xlsx"
        };
        int file_count = 0;
        std::set<std::string> found_exts;
        try {
            for (const auto& e : fs::directory_iterator(".")) {
                if (!e.is_regular_file()) continue;
                std::string ext = e.path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                if (std::find(init_exts.begin(), init_exts.end(), ext) != init_exts.end()) {
                    ++file_count;
                    found_exts.insert(ext);
                }
            }
        } catch (...) {}
        if (file_count > 0) {
            std::string exts;
            for (const auto& e : found_exts) exts += e + " ";
            if (!exts.empty() && exts.back() == ' ') exts.pop_back();
            init_suggestion = "Found " + std::to_string(file_count) + " file(s) ("
                              + exts + ") in current folder. Run /init to analyze your materials.";
        }
    }

    // ── Web server setup (Crow routes) ────────────────────────────────────────
    crow::SimpleApp crow_app;
    crow_app.loglevel(crow::LogLevel::Warning);

    // GET / — serve web UI
    CROW_ROUTE(crow_app, "/")([]{
        crow::response res(MEEPLE_WEB_PAGE);
        res.set_header("Content-Type", "text/html; charset=utf-8");
        return res;
    });

    // GET /api/poll?since=N — return new messages
    CROW_ROUTE(crow_app, "/api/poll")
    ([](const crow::request& req) {
        int since = 0;
        auto since_str = req.url_params.get("since");
        if (since_str) { try { since = std::stoi(since_str); } catch (...) {} }
        crow::response res(g_web.poll_json(since));
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // GET /api/game_state — current game board + title
    CROW_ROUTE(crow_app, "/api/game_state")([]{
        crow::response res(g_web.game_state_json());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // POST /api/chat — enqueue a user message
    CROW_ROUTE(crow_app, "/api/chat").methods("POST"_method)
    ([](const crow::request& req) {
        try {
            auto body = json::parse(req.body);
            std::string inp = body.value("input", "");
            if (!inp.empty()) {
                // Echo user message to chat immediately
                g_web.push_chat(inp, false, "user");
                // Enqueue job
                g_web.push_job("chat", inp);
            }
        } catch (...) {}
        return crow::response(200, "{\"ok\":true}");
    });

    // POST /api/game_input — human game move
    CROW_ROUTE(crow_app, "/api/game_input").methods("POST"_method)
    ([](const crow::request& req) {
        try {
            auto body = json::parse(req.body);
            std::string inp = body.value("input", "");
            if (!inp.empty()) g_web.push_job("game", inp);
        } catch (...) {}
        return crow::response(200, "{\"ok\":true}");
    });

    // POST /api/approve — user approved pending action
    CROW_ROUTE(crow_app, "/api/approve").methods("POST"_method)
    ([](const crow::request& req) {
        try {
            auto body = json::parse(req.body);
            bool approved = body.value("approved", false);
            g_web.resolve_approval(approved);
        } catch (...) { g_web.resolve_approval(false); }
        return crow::response(200, "{\"ok\":true}");
    });

    // POST /api/input — user provided text input for prompt
    CROW_ROUTE(crow_app, "/api/input").methods("POST"_method)
    ([](const crow::request& req) {
        try {
            auto body = json::parse(req.body);
            std::string text = body.value("text", "");
            g_web.resolve_input(text);
        } catch (...) { g_web.resolve_input(""); }
        return crow::response(200, "{\"ok\":true}");
    });

    // POST /api/cancel — interrupt current LLM call (user pressed Esc).
    // If no chat LLM is in flight, Esc targets the background batch sim instead
    // (g_sim.cancel — separate flag, since the REPL resets g_cancel_requested
    // on every new user input).
    CROW_ROUTE(crow_app, "/api/cancel").methods("POST"_method)
    ([]() {
        g_cancel_requested = true;
        if (!g_web.processing.load() && g_sim.is_running())
            g_sim.cancel = true;
        return crow::response(200, "{\"ok\":true}");
    });

    // POST /api/close_panel — hide game panel without LLM interaction
    CROW_ROUTE(crow_app, "/api/close_panel").methods("POST"_method)
    ([]() {
        g_web.clear_board_renderer();
        g_web.set_board("");
        g_web.game_doc_mode = false;
        g_web.game_visible = false;
        g_web.set_doc_path("");
        return crow::response(200, "{\"ok\":true}");
    });

    // POST /api/refresh_doc — re-read current document and push updated content
    CROW_ROUTE(crow_app, "/api/refresh_doc").methods("POST"_method)
    ([]() {
        std::string path = g_web.get_doc_path();
        if (path.empty()) return crow::response(400, "{\"error\":\"no doc open\"}");
        if (!fs::exists(path)) return crow::response(404, "{\"error\":\"file not found\"}");
        std::string content = read_file_text(path);
        if (content.empty()) return crow::response(400, "{\"error\":\"empty file\"}");
        g_web.set_board(content);
        return crow::response(200, "{\"ok\":true}");
    });

    // GET /api/analysis — structured stats from the last /analyze run
    CROW_ROUTE(crow_app, "/api/analysis")([]{
        std::string aj = g_web.get_analysis();
        crow::response res(aj.empty() ? std::string("{\"available\":false}") : aj);
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // POST /api/close_analysis — hide the analysis panel
    CROW_ROUTE(crow_app, "/api/close_analysis").methods("POST"_method)
    ([]() {
        g_web.analysis_visible = false;
        return crow::response(200, "{\"ok\":true}");
    });

    // Ctrl+C: set shutdown flags and wake the job loop; main() unwinds and
    // exits normally. No std::exit here — calling it from a signal handler
    // runs atexit/static destructors while other threads are mid-flight.
    std::signal(SIGINT, [](int) {
        g_web.running = false;
        g_cancel_requested = true;   // abort any in-flight LLM curl call
        g_sim.cancel = true;         // stop background batch sim
        g_web.job_cv.notify_all();   // pragmatic: not strictly async-signal-safe
    });

    // ── Start server / init terminal ─────────────────────────────────────────
    if (g_web_mode) {
        std::string web_url = "http://localhost:" + std::to_string(g_web_port);
        // Populate initial chat messages
        g_web.push_chat("MeepleMind — board game design & balance testing", false, "system");
        if (!g_cfg.project_title.empty())
            g_web.push("project_title", g_cfg.project_title);
        print_startup_status();
        if (!design_hist.empty()) {
            // Replay history to browser
            for (const auto& m : design_hist) {
                std::string ag = m.player_id; // "user", "ORCHESTRATOR", "CODER", etc.
                if (ag.empty()) ag = (m.role == "user") ? "user" : "ORCHESTRATOR";
                g_web.push_chat(m.content, false, ag);
            }
            int turns = (int)design_hist.size() / 2;
            g_web.push_chat("── session resumed (" + std::to_string(turns) + " turns) ──", false, "system");
        } else {
            g_web.push_chat("Type a message or /help for commands.", false, "system");
        }
        if (!init_suggestion.empty())
            g_web.push_chat(init_suggestion, false, "system");
        // Run Crow in background — main thread handles job queue
        std::thread([&crow_app]() {
            crow_app.port(g_web_port).signal_clear().run();
        }).detach();
        std::cout << "\nMeepleMind web UI: " << web_url << "\n" << std::flush;
        // Open browser after brief delay to let server bind
        std::thread([web_url]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
#if defined(__APPLE__)
            std::system(("open " + web_url).c_str());
#elif defined(_WIN32)
            std::system(("start " + web_url).c_str());
#else
            std::system(("xdg-open " + web_url + " &").c_str());
#endif
        }).detach();
    } else {
        print_banner();
        print_help();
        print_startup_status();
        if (!design_hist.empty()) {
            int turns = (int)design_hist.size() / 2;
            std::cout << C::GRY << "[SYSTEM] Resuming previous session (" << turns << " turns). /clear to start fresh.\n" << C::R;
        }
        if (!init_suggestion.empty())
            std::cout << C::YLW << "[TIP] " << init_suggestion << C::R << "\n";
    }

    // ────────────────────────────────────────────────────────────────────────
    // REPL / job loop — web: blocks on job queue; terminal: reads stdin
    // ────────────────────────────────────────────────────────────────────────

    // (Dead code below removed)
#if 0
    // Tab completion — context-aware for /sim args, generic for everything else
    rl_attempted_completion_function = [](const char* text, int start, int) -> char** {
        rl_attempted_completion_over = 1;
        std::string line(rl_line_buffer ? rl_line_buffer : "");
        std::string word(text ? text : "");

        // ── /sim context: complete player specs and num_games ──────────────
        bool in_sim = (line.rfind("/sim", 0) == 0 && (line.size() == 4 || line[4] == ' '));
        if (in_sim && start > 0) {
            // Build candidate list: script names, numbers, player specs
            std::vector<std::string> cands;

            // Available scripts (for future /sim --script= support or just context)
            auto scripts = list_scripts();
            for (auto& s : scripts) cands.push_back(s);

            // num_games suggestions (only if no number typed yet)
            bool has_num = false;
            for (auto& c : {"1 ","5 ","10 ","20 ","50 ","100 "}) {
                // check if a standalone number already present
                bool skip = false;
                for (auto& sc : scripts) if (line.find(sc) != std::string::npos) skip = true;
                (void)c; (void)skip;
            }
            for (auto& n : {"1 ","5 ","10 ","20 ","50 ","100 "}) cands.push_back(n);

            // Player provider specs
            for (auto& slot : {"p1:","p2:","p3:"}) {
                cands.push_back(std::string(slot) + "human");
                cands.push_back(std::string(slot) + "ollama/");
                cands.push_back(std::string(slot) + "claude/");
                cands.push_back(std::string(slot) + "gemini/");
                cands.push_back(std::string(slot) + "openai/");
                cands.push_back(std::string(slot) + "openrouter/");
            }

            // Filter by current word prefix
            std::vector<std::string> matches;
            for (auto& c : cands) {
                if (c.rfind(word, 0) == 0) matches.push_back(c);
            }
            if (matches.empty()) return nullptr;

            // Convert to char** for readline
            char** arr = (char**)malloc(sizeof(char*) * (matches.size() + 2));
            for (size_t i = 0; i < matches.size(); ++i)
                arr[i] = strdup(matches[i].c_str());
            arr[matches.size()]   = nullptr;
            // Set common prefix as first entry (readline uses arr[0] as display prefix)
            if (matches.size() == 1) {
                arr[0] = strdup(matches[0].c_str());
                arr[1] = nullptr;
            }
            return arr;
        }

        // ── /load context: complete script names ──────────────────────────
        bool in_load = (line.rfind("/load ", 0) == 0);
        if (in_load) {
            auto scripts = list_scripts();
            std::vector<std::string> matches;
            for (auto& s : scripts)
                if (s.rfind(word, 0) == 0) matches.push_back(s);
            if (matches.empty()) return nullptr;
            char** arr = (char**)malloc(sizeof(char*) * (matches.size() + 1));
            for (size_t i = 0; i < matches.size(); ++i)
                arr[i] = strdup(matches[i].c_str());
            arr[matches.size()] = nullptr;
            return arr;
        }

        // ── Start of line: complete commands and @agents ──────────────────
        if (start == 0) {
            static const char* completions[] = {
                "/scripts", "/load ", "/sim ", "/resume ", "/analyze", "/settings",
                "/set ", "/clear", "/compact", "/help", "/quit", "/init ",
                "@mechanic ", "@coder ", "@sim ", "@balance ", "@playtester ",
                nullptr
            };
            return rl_completion_matches(text, [](const char* t, int state) -> char* {
                static int idx;
                static const char* completions[] = {
                    "/scripts", "/load ", "/sim ", "/resume ", "/analyze", "/settings",
                    "/set ", "/clear", "/help", "/quit", "/init ",
                    "@mechanic ", "@coder ", "@sim ", "@balance ", "@playtester ",
                    nullptr
                };
                if (state == 0) idx = 0;
                while (completions[idx]) {
                    const char* c = completions[idx++];
                    if (strncmp(c, t, strlen(t)) == 0) return strdup(c);
                }
                return nullptr;
            });
        }

        return nullptr;
    };
#endif

    // ── Main loop ─────────────────────────────────────────────────────────────
    while (true) {
        if (g_web_mode) {
            // Block until a job arrives from the browser
            std::string job_type, job_input;
            if (!g_web.wait_job(job_type, job_input)) break;

            if (job_type == "game") {
                process_game_input(job_input);
                continue;
            }
            // Echo already pushed by /api/chat route
            input = job_input;
        } else {
            printf("\033[32m> \033[0m");
            fflush(stdout);
            if (!std::getline(std::cin, input)) break;
            if (input.empty()) continue;
        }

        // ── Built-in commands ────────────────────────────────────────────────

        if (input == "/quit" || input == "/exit") break;

        if (input == "/help") { print_help(); continue; }

        if (input == "/settings") { print_settings(); print_startup_status(); continue; }

        if (input == "/debug" || input.rfind("/debug ", 0) == 0) {
            std::string arg = input.size() > 6 ? input.substr(7) : "";
            while (!arg.empty() && arg[0] == ' ') arg = arg.substr(1);
            if (arg == "off" || (arg.empty() && g_debug)) {
                g_debug = false;
                nc_out(C::GRY + "Debug log OFF.\n" + C::R);
            } else {
                g_debug = true;
                if (!arg.empty()) g_debug_path = arg;
                // Write header to log
                std::ofstream lf(g_debug_path, std::ios::app);
                auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                std::ostringstream ts; ts << std::put_time(std::localtime(&t), "%Y-%m-%d %H:%M:%S");
                if (lf.is_open()) lf << "\n=== MeepleMind debug session " << ts.str() << " ===\n";
                nc_out(C::GRN + "Debug log ON → " + g_debug_path + "\n" + C::R);
            }
            continue;
        }

        if (input == "/profiles" || input == "/profile") {
            std::string s = "\n" + C::B + "AI profiles:\n" + C::R;
            if (g_cfg.ai_profiles.empty()) {
                s += C::GRY + "  (none)\n" + C::R;
                s += "  Add: /profile add <name> <provider> <model>\n";
                s += "  Example: /profile add gemini openrouter google/gemini-2.0-flash-exp\n";
            } else {
                for (auto& p : g_cfg.ai_profiles) {
                    s += "  " + C::GRN + p.name + C::R + "  →  " + p.provider + " / " + p.model;
                    if (!p.url.empty()) s += "  [" + p.url + "]";
                    s += "\n";
                }
            }
            s += "\n";
            nc_out(s);
            continue;
        }

        if (input.rfind("/profile ", 0) == 0) {
            std::string rest = input.substr(9);
            while (!rest.empty() && rest[0] == ' ') rest = rest.substr(1);
            if (rest.rfind("add ", 0) == 0) {
                std::istringstream ps(rest.substr(4));
                std::string name, provider, model, url;
                ps >> name >> provider;
                std::getline(ps >> std::ws, model);
                // optional url at end after space
                auto sp = model.rfind(' ');
                if (sp != std::string::npos && model.substr(sp+1).rfind("http", 0) == 0) {
                    url   = model.substr(sp + 1);
                    model = model.substr(0, sp);
                }
                if (name.empty() || provider.empty() || model.empty()) {
                    nc_err("Usage: /profile add <name> <provider> <model> [url]\n"
                           "Example: /profile add gemini openrouter google/gemini-2.0-flash-exp\n");
                } else {
                    AiProfile p; p.name = name; p.provider = provider; p.model = model; p.url = url;
                    auto it = std::find_if(g_cfg.ai_profiles.begin(), g_cfg.ai_profiles.end(),
                                           [&](const AiProfile& x){ return x.name == name; });
                    if (it != g_cfg.ai_profiles.end()) *it = p;
                    else g_cfg.ai_profiles.push_back(p);
                    save_settings();
                    nc_out(C::GRN + "  Profile added: " + name + " → " + provider + " / " + model + C::R + "\n");
                    dlog("profile", "add: " + name + " " + provider + "/" + model);
                }
            } else if (rest.rfind("del ", 0) == 0) {
                std::string name = rest.substr(4);
                while (!name.empty() && name[0] == ' ') name = name.substr(1);
                auto it = std::find_if(g_cfg.ai_profiles.begin(), g_cfg.ai_profiles.end(),
                                       [&](const AiProfile& x){ return x.name == name; });
                if (it == g_cfg.ai_profiles.end()) {
                    nc_err("Profile not found: " + name + "\n");
                } else {
                    g_cfg.ai_profiles.erase(it);
                    save_settings();
                    nc_out(C::GRY + "  Profile removed: " + name + "\n" + C::R);
                }
            } else {
                nc_err("Usage: /profile add <name> <provider> <model>\n"
                       "       /profile del <name>\n");
            }
            continue;
        }

        if (input == "/display" || input.rfind("/display ", 0) == 0) {
            std::string sub = input.size() > 9 ? input.substr(9) : ""; // after "/display "
            // trim leading space
            while (!sub.empty() && sub[0] == ' ') sub = sub.substr(1);

            if (sub == "list") {
                display_list();
            } else if (sub.rfind("save", 0) == 0) {
                std::string name = sub.size() > 4 ? sub.substr(5) : "";
                while (!name.empty() && name[0] == ' ') name = name.substr(1);
                display_save(name);
            } else if (sub.rfind("load", 0) == 0) {
                std::string name = sub.size() > 4 ? sub.substr(5) : "";
                while (!name.empty() && name[0] == ' ') name = name.substr(1);
                if (name.empty()) { nc_out(C::YLW + "Usage: /display load <name>\n" + C::R); }
                else {
                    if (g_web_mode) g_web.processing = true;
                    display_load(name);
                    if (g_web_mode) g_web.processing = false;
                }
            } else if (sub.rfind("refine", 0) == 0) {
                std::string instr = sub.size() > 6 ? sub.substr(7) : "";
                while (!instr.empty() && instr[0] == ' ') instr = instr.substr(1);
                if (instr.empty()) { nc_out(C::YLW + "Usage: /display refine <instructions>\n" + C::R); }
                else {
                    if (g_web_mode) g_web.processing = true;
                    game_llm_refine_renderer(instr);
                    if (g_web_mode) g_web.processing = false;
                }
            } else {
                // Plain /display → toggle
                g_cfg.llm_render_game = !g_cfg.llm_render_game;
                nc_out(C::GRY + "Display mode: "
                       + (g_cfg.llm_render_game ? "LLM-rendered HTML (AI generates visual board)"
                                                : "raw Lua output")
                       + C::R + "\n");
                if (g_cfg.llm_render_game && g_game.active) {
                    if (g_web_mode) g_web.processing = true;
                    game_llm_render_display();
                    if (g_web_mode) g_web.processing = false;
                } else if (!g_cfg.llm_render_game && g_game.active) {
                    if (g_web_mode) g_web.clear_board_renderer();
                    game_show_display();
                }
            }
            continue;
        }

        if (input == "/clear") {
            design_hist.clear();
            fs::remove(HIST_FILE);
            nc_out(C::GRY + "Design history cleared.\n" + C::R);
            continue;
        }

        if (input == "/compact") {
            if (design_hist.size() < 4) {
                nc_out(C::GRY + "History too short to compact.\n" + C::R);
            } else {
                nc_out(C::GRY + "Compacting " + std::to_string(design_hist.size()) + " messages...\n" + C::R);
                if (compact_design_history(design_hist))
                    nc_out(C::GRY + "Compacted → 2 messages (summary).\n" + C::R);
                else
                    nc_err("Compact failed — LLM error.\n");
            }
            continue;
        }

        if (input == "/designer" || input.rfind("/designer ", 0) == 0) {
            std::string sub = (input.size() > 10) ? input.substr(10) : "";
            while (!sub.empty() && sub[0] == ' ') sub = sub.substr(1);

            if (sub.empty() || sub == "show") {
                json arr = get_designer_profile_json();
                if (arr.empty()) {
                    nc_out(C::GRY + "No designer profile yet. It builds automatically as you chat.\n"
                           "  Path: " + designer_profile_path() + "\n" + C::R);
                } else {
                    std::string s = "\nDesigner profile (" + designer_profile_path() + "):\n";
                    int i = 1;
                    for (const auto& n : arr)
                        if (n.is_string()) s += "  " + std::to_string(i++) + ". " + n.get<std::string>() + "\n";
                    s += "\n  /designer add <note>   — add manually\n"
                         "  /designer del <n>     — remove note #n\n"
                         "  /designer clear       — wipe all\n\n";
                    nc_out(s);
                }
            } else if (sub.rfind("add ", 0) == 0) {
                std::string note = sub.substr(4);
                while (!note.empty() && note[0] == ' ') note = note.substr(1);
                if (add_designer_note(note))
                    nc_out(C::GRN + "Profile note added.\n" + C::R);
                else
                    nc_out(C::GRY + "Note already present.\n" + C::R);
            } else if (sub.rfind("del ", 0) == 0) {
                try {
                    int n = std::stoi(sub.substr(4));
                    if (remove_designer_note(n))
                        nc_out(C::GRN + "Note " + std::to_string(n) + " removed.\n" + C::R);
                    else
                        nc_err("Invalid note number.\n");
                } catch (...) { nc_err("Usage: /designer del <number>\n"); }
            } else if (sub == "clear") {
                clear_designer_profile();
                nc_out(C::GRY + "Designer profile cleared.\n" + C::R);
            } else {
                nc_err("Usage: /designer [show|add <note>|del <n>|clear]\n");
            }
            continue;
        }

        if (input == "/interview" || input.rfind("/interview ", 0) == 0) {
            std::string topic = (input.size() > 11) ? input.substr(11) : "";
            while (!topic.empty() && topic[0] == ' ') topic = topic.substr(1);
            if (topic.empty()) topic = "concept";
            run_interview(topic, design_hist);
            continue;
        }

        if (input == "/design"  || input.rfind("/design ", 0) == 0 ||
            input == "@design"  || input.rfind("@design ", 0) == 0) {
            std::string sub = (input.size() > 8) ? input.substr(8) : "";
            while (!sub.empty() && sub[0] == ' ') sub = sub.substr(1);
            if (sub == "reset") {
                g_design_flow = DesignFlow{};
                nc_out(C::GRY + "[DESIGN] Pipeline reset. /design to start fresh.\n" + C::R);
            } else if (sub == "status") {
                std::string state = g_design_flow.active    ? "Active"
                                  : g_design_flow.completed ? "Completed (/design to start new, /rules to regenerate rulebook)"
                                                            : "Not active";
                std::string s = "[DESIGN] " + state + " — " + design_phase_list() + "\n";
                if (!g_design_flow.gdd.empty())
                    s += "GDD: " + std::to_string(g_design_flow.gdd.size()) + " chars\n";
                nc_out(s);
            } else if (sub == "skip") {
                if (!g_design_flow.active) {
                    nc_err("[DESIGN] Nothing to skip — pipeline not active. Start with /design.\n");
                } else if (g_design_flow.phase >= DESIGN_NPHASES - 1) {
                    nc_err("[DESIGN] Already at the last phase.\n");
                } else {
                    nc_out(C::GRY + "[DESIGN] Skipping phase '"
                           + DESIGN_PHASES[g_design_flow.phase] + "'.\n" + C::R);
                    g_design_flow.phase++;
                    nc_out(C::GRY + "[DESIGN] Now at: " + design_phase_list()
                           + " — /design to run it.\n" + C::R);
                }
            } else if (!sub.empty()) {
                nc_err("Usage: /design [reset|status|skip]\n");
            } else {
                run_design_pipeline(design_hist);
            }
            continue;
        }

        if (input == "/rules" || input.rfind("/rules ", 0) == 0) {
            if (g_web_mode) g_web.processing = true;
            generate_rulebook(design_hist);
            if (g_web_mode) g_web.processing = false;
            continue;
        }

        if (input == "/scripts") {
            auto scripts = list_scripts();
            if (scripts.empty()) {
                nc_out(C::YLW + "No scripts in " + g_cfg.scripts_path + C::R + "\n");
            } else {
                std::string s = "\n";
                for (const auto& sc : scripts) {
                    std::string mark = (sc == g_cfg.active_script) ? C::GRN + " ← active" + C::R : "";
                    s += "  " + sc + mark + "\n";
                }
                s += "\n";
                nc_out(s);
            }
            continue;
        }

        if (input == "/title" || input.rfind("/title ", 0) == 0) {
            std::string arg = input.size() > 7 ? input.substr(7) : "";
            while (!arg.empty() && arg[0] == ' ') arg = arg.substr(1);
            if (arg.empty()) {
                nc_out("  Project: " + (g_cfg.project_title.empty() ? "(none)" : g_cfg.project_title) + "\n");
                nc_out(C::GRY + "  Usage: /title <name>  — set project title shown in the UI\n" + C::R);
            } else {
                g_cfg.project_title = arg;
                save_settings();
                if (g_web_mode) g_web.push("project_title", arg);
                nc_out(C::GRY + "  Project title → " + arg + C::R + "\n");
            }
            continue;
        }

        if (input == "/view" || input.rfind("/view ", 0) == 0) {
            if (!g_web_mode) { nc_err("  /view requires web mode\n"); continue; }
            std::string arg = input.size() > 6 ? input.substr(6) : "";
            while (!arg.empty() && arg[0] == ' ') arg = arg.substr(1);
            if (arg.empty()) {
                nc_out(C::YLW + "Usage: /view <filename>  — or /view close to close the panel\n" + C::R);
            } else if (arg == "close") {
                g_web.clear_board_renderer();
                g_web.set_board("");
                g_web.game_doc_mode = false;
                g_web.game_visible = false;
                nc_out(C::GRY + "  Document panel closed.\n" + C::R);
            } else {
                if (!fs::exists(arg)) {
                    nc_err(C::RED + "[ERROR] Not found: " + arg + C::R + "\n");
                } else {
                    std::string content = read_file_text(arg);
                    if (content.empty()) {
                        nc_err(C::RED + "[ERROR] Empty or unreadable: " + arg + C::R + "\n");
                    } else {
                        auto fname = fs::path(arg).filename().string();
                        g_web.set_title(fname);
                        g_web.set_board_renderer("(raw) => renderMarkdown(raw)");
                        g_web.set_board(content);
                        g_web.game_doc_mode = true;
                        g_web.game_visible = true;
                        g_web.set_doc_path(arg);
                        nc_out(C::GRY + "  Viewing: " + fname + C::R + "\n");
                    }
                }
            }
            continue;
        }

        if (input.rfind("/load ", 0) == 0) {
            std::string name = input.substr(6);
            while (!name.empty() && name[0] == ' ') name = name.substr(1);
            std::string path = g_cfg.scripts_path + name;
            if (!fs::exists(path)) {
                nc_err(C::RED + "[ERROR] Not found: " + path + C::R + "\n");
            } else {
                g_cfg.active_script = name;
                save_settings();
                say(Agent::SIM_DIRECTOR, "Active script → " + name);
            }
            continue;
        }

        if (input == "/set") {
            std::string s;
            s += "\n" + C::B + "Settable keys:\n" + C::R;
            s += "  provider <ollama|gemini|openai|claude|openrouter>   design LLM provider\n";
            s += "  model    <model_name>       design LLM model\n\n";
            s += "  ollama_url   <url>          Ollama endpoint (default: http://localhost:11434)\n";
            s += "  ollama_model <name>         default Ollama model\n\n";
            s += "  or_key   <key>              OpenRouter API key\n";
            s += "  or_model <provider/model>   OpenRouter model\n\n";
            s += "  claude_key   <key>          Anthropic API key\n";
            s += "  claude_model <name>\n\n";
            s += "  gemini_key   <key>          Google Gemini API key\n";
            s += "  gemini_model <name>\n\n";
            s += "  openai_key   <key>\n";
            s += "  openai_model <name>\n";
            s += "  openai_url   <url>          custom OpenAI-compatible endpoint\n\n";
            s += "  brave_key <key>             Brave Search API key (optional)\n\n";
            s += "  scripts_path  <path>\n";
            s += "  sessions_path <path>\n\n";
            s += C::B + "Game players use profiles, not /set:\n" + C::R;
            s += "  /profile add gemini openrouter google/gemini-2.0-flash-exp\n";
            s += "  /profile add localpc ollama llama3.2 http://192.168.1.5:11434\n";
            s += "  /profile del <name>\n\n";
            nc_out(s);
            continue;
        }

        if (input.rfind("/set ", 0) == 0) {
            std::istringstream ss(input.substr(5));
            std::string key, val;
            ss >> key;
            std::getline(ss >> std::ws, val);
            if      (key == "provider")      {
                g_cfg.design_provider = str_to_provider(val);
                switch (g_cfg.design_provider) {
                    case AIProvider::GEMINI:     g_cfg.design_model = gemini_model;     break;
                    case AIProvider::OPENAI:     g_cfg.design_model = openai_model;     break;
                    case AIProvider::CLAUDE:     g_cfg.design_model = claude_model;     break;
                    case AIProvider::OPENROUTER: g_cfg.design_model = openrouter_model; break;
                    default:                     g_cfg.design_model = ollama_model;     break;
                }
            }
            else if (key == "model")         {
                g_cfg.design_model = val;
                // Keep per-provider cache in sync
                switch (g_cfg.design_provider) {
                    case AIProvider::CLAUDE:     claude_model      = val; break;
                    case AIProvider::OPENROUTER: openrouter_model  = val; break;
                    case AIProvider::OPENAI:     openai_model      = val; break;
                    case AIProvider::GEMINI:     gemini_model      = val; break;
                    default:                     ollama_model      = val; break;
                }
            }
            else if (key == "scripts_path")  { g_cfg.scripts_path = val; ensure_slash(g_cfg.scripts_path); }
            else if (key == "sessions_path") { g_cfg.sessions_path = val; ensure_slash(g_cfg.sessions_path); }
            else if (key == "ollama_model")  { ollama_model   = val; }
            else if (key == "ollama_url")    { ollama_baseUrl = val; }
            else if (key == "openai_url")    { openai_baseUrl = val; }
            else if (key == "gemini_key")    { gemini_key = val; }
            else if (key == "gemini_model")  { gemini_model = val; }
            else if (key == "openai_key")    { openai_api_key = val; }
            else if (key == "openai_model")  { openai_model = val; }
            else if (key == "claude_key")    { claude_api_key = val; }
            else if (key == "claude_model")  { claude_model = val; }
            else if (key == "or_key")        { openrouter_api_key = val; }
            else if (key == "or_model")      { openrouter_model = val; }
            else if (key == "brave_key")     { brave_key = val; }
            else { nc_err("Unknown key: " + key + ". Type /set for list.\n"); continue; }
            save_settings();
            nc_out(C::GRY + "  " + key + " = " + val
                   + "  (provider: " + provider_to_str(g_cfg.design_provider)
                   + " / model: " + g_cfg.design_model + ")\n" + C::R);
            continue;
        }

        if (input == "/sim" || input.rfind("/sim ", 0) == 0) {
            if (g_cfg.active_script.empty()) {
                std::string s = C::YLW + "No active script. Load one first:\n" + C::R;
                auto scripts = list_scripts();
                if (!scripts.empty()) {
                    for (auto& sc : scripts) s += C::GRY + "  /load " + sc + "\n" + C::R;
                } else {
                    s += C::GRY + "  No scripts found in " + g_cfg.scripts_path + "\n" + C::R;
                }
                s += C::GRY + "\nSyntax:\n"
                    "  /sim [N] [p1:SPEC] [p2:SPEC] ...\n"
                    "  SPEC = human | ollama/model | claude/model | gemini/model | openai/model | openrouter/model\n"
                    "Examples:\n"
                    "  /sim p1:human p2:ollama/llama3.2\n"
                    "  /sim 50 p1:claude/haiku p2:gemini/flash\n" + C::R;
                nc_out(s);
                continue;
            }
            std::string args = input.size() > 4 ? input.substr(5) : "";
            if (args.empty()) args = "1";
            SimConfig cfg = parse_sim_command(args, design_hist);
            cfg.script = g_cfg.active_script;
            run_simulation(cfg);
            continue;
        }

        if (input == "/resume" || input.rfind("/resume ", 0) == 0) {
            std::string file = input.size() > 8 ? input.substr(8) : g_last_session_file;
            while (!file.empty() && file[0] == ' ') file = file.substr(1);
            if (file.empty()) {
                nc_err("Usage: /resume <session.jsonl>\n");
                continue;
            }
            if (!file.empty() && file[0] != '/' && file.find('/') == std::string::npos)
                file = g_cfg.sessions_path + file;
            run_resume(file);
            g_last_session_file = file;
            continue;
        }

        if (input == "/analyze" || input.rfind("/analyze ", 0) == 0) {
            std::string args_str = input.size() > 9 ? input.substr(9) : "";
            while (!args_str.empty() && args_str[0] == ' ') args_str = args_str.substr(1);

            std::vector<std::string> file_args;
            if (args_str.empty()) {
                // No args: use last session file or find newest
                std::string file = g_last_session_file;
                if (file.empty()) {
                    std::filesystem::file_time_type newest_time;
                    for (const auto& e : fs::directory_iterator(g_cfg.sessions_path)) {
                        if (e.path().extension() == ".jsonl" &&
                            e.path().filename().string().find("header") == std::string::npos) {
                            if (file.empty() || e.last_write_time() > newest_time) {
                                file = e.path().string();
                                newest_time = e.last_write_time();
                            }
                        }
                    }
                }
                if (file.empty()) { nc_err("No session file found. Run /sim first.\n"); continue; }
                file_args.push_back(file);
            } else {
                // Split args on spaces, prepend sessions_path to bare filenames
                std::istringstream iss(args_str);
                std::string token;
                while (iss >> token) {
                    if (token[0] != '/' && token.find('/') == std::string::npos)
                        token = g_cfg.sessions_path + token;
                    file_args.push_back(token);
                }
            }
            run_analyze(file_args, design_hist);
            continue;
        }

        if (input == "/init" || input.rfind("/init ", 0) == 0) {
            std::string folder = input.size() > 6 ? input.substr(6) : ".";
            while (!folder.empty() && folder[0] == ' ') folder = folder.substr(1);
            if (folder.empty()) folder = ".";
            run_init(folder, design_hist);
            continue;
        }

        // ── Unknown /command detection ───────────────────────────────────────
        // If input starts with / but matched nothing above, don't call the LLM.
        if (!input.empty() && input[0] == '/') {
            static const std::vector<std::string> known_cmds = {
                "/help", "/settings", "/set", "/scripts", "/load", "/view", "/title", "/sim",
                "/profiles", "/profile", "/debug", "/clear", "/compact", "/designer", "/interview", "/analyze",
                "/resume", "/init", "/quit", "/exit", "/display", "/design", "/rules"
            };
            // Extract command word (before first space)
            std::string typed = input;
            auto sp = typed.find(' ');
            if (sp != std::string::npos) typed = typed.substr(0, sp);
            std::string typed_lower = typed;
            std::transform(typed_lower.begin(), typed_lower.end(), typed_lower.begin(), ::tolower);

            std::string best;
            int best_dist = INT_MAX;
            for (auto& cmd : known_cmds) {
                int d = edit_distance(typed_lower, cmd);
                if (d < best_dist) { best_dist = d; best = cmd; }
            }
            std::string msg = "Unknown command '" + typed + "'.";
            if (best_dist <= 3)
                msg += " Did you mean " + C::GRN + best + C::R + "?";
            else
                msg += " Type /help for the command list.";
            nc_err(msg + "\n");
            continue;
        }

        // ── Agent dispatch ───────────────────────────────────────────────────

        auto commit_exchange = [&](const std::string& user_msg, const std::string& asst_reply,
                                   const std::string& asst_agent = "ORCHESTRATOR") {
            design_hist.push_back({"user",      user_msg,   "user"});
            design_hist.push_back({"assistant", asst_reply, asst_agent});
            // Auto-compact if history exceeds threshold
            if ((int)design_hist.size() >= HIST_AUTO_COMPACT) {
                nc_out(C::GRY + "[SYSTEM] History long (" + std::to_string(design_hist.size())
                       + " msgs) — compacting...\n" + C::R);
                if (compact_design_history(design_hist))
                    nc_out(C::GRY + "[SYSTEM] Compacted. Use /compact anytime to do this manually.\n" + C::R);
            } else {
                save_design_history(design_hist);
            }
        };

        Agent target = detect_agent(input);
        std::string prompt = input;

        // Strip @prefix if present
        if (input[0] == '@') prompt = strip_prefix(input);
        if (prompt.empty()) continue;

        dlog("user_input", input);
        g_cancel_requested = false;
        if (g_web_mode) g_web.processing = true;
        nc_out(C::GRY + agent_tag(target) + " thinking..." + C::R + "\n");

        auto th = trim_history(design_hist, g_cfg.max_history_turns);
        std::string reply;

        auto is_cancelled_reply = [](const std::string& r) {
            return r.find("\"cancelled\"") != std::string::npos
                && r.find("\"error\"") != std::string::npos;
        };

        if (target == Agent::CODER) {
            prompt = build_coder_prompt(prompt, !g_cfg.active_script.empty());
            reply = coder_llm_call(th, prompt);
        } else if (target == Agent::ORCHESTRATOR) {
            g_pending_sim.reset();
            g_design_hist = &design_hist;
            reply = orchestrator_llm_call(th, prompt);
            if (is_cancelled_reply(reply)) {
                nc_out(C::GRY + "[SYSTEM] Cancelled.\n" + C::R);
                if (g_web_mode) g_web.processing = false;
                continue;
            }
            // say() before run_simulation so orchestrator text appears first
            say(target, reply);
            commit_exchange(input, reply, agent_name(target));
            if (g_web_mode) g_web.processing = false; // reset before deferred sim
            // Run deferred simulation at top-level stack (not inside tool loop)
            if (g_pending_sim) {
                run_simulation(*g_pending_sim);
                g_pending_sim.reset();
            }
            if (g_pending_interview) {
                run_interview(*g_pending_interview, design_hist);
                g_pending_interview.reset();
            }
            if (g_pending_design) {
                g_pending_design = false;
                run_design_pipeline(design_hist);
            }
            continue;
        } else if (target == Agent::MECHANIC) {
            // Inject relevant knowledge base entries into the prompt
            std::string kb_ctx = kb::query_context(g_cfg.knowledge_path, prompt, 4, 0.5f);
            std::string augmented = kb_ctx.empty() ? prompt : kb_ctx + prompt;
            reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                             PROMPT_MECHANIC + designer_profile_block(), th, augmented);
        } else {
            reply = llm_call(g_cfg.design_provider, g_cfg.design_model,
                             agent_system_prompt(target), th, prompt);
        }

        if (is_cancelled_reply(reply)) {
            nc_out(C::GRY + "[SYSTEM] Cancelled.\n" + C::R);
            if (g_web_mode) g_web.processing = false;
            continue;
        }

        say(target, reply);
        commit_exchange(input, reply, agent_name(target));

        // Fallback: if CODER replied with a Lua block (e.g. Ollama, no tools), offer to save
        if (target == Agent::CODER) {
            auto blocks = extract_lua_blocks(reply);
            if (!blocks.empty()) {
                nc_out("[CODER] Lua code detected. Save as script? (enter name or blank to skip): ");
                std::string name;
                if (g_web_mode) {
                    name = g_web.wait_input("Save Lua script as? (filename without .lua, or leave blank to skip)");
                } else {
                    std::getline(std::cin, name);
                }
                if (!name.empty()) {
                    if (save_script(name, blocks[0])) {
                        std::string fname = name;
                        if (fname.size() < 4 || fname.substr(fname.size()-4) != ".lua") fname += ".lua";
                        g_cfg.active_script = fname;
                        save_settings();
                        say(Agent::CODER, "Saved → " + g_cfg.scripts_path + fname
                            + "\n  Active script updated.");
                    } else {
                        nc_err(C::RED + "[ERROR] Could not save script.\n" + C::R);
                    }
                }
            }
        }
        if (g_web_mode) g_web.processing = false;
    }

    // Stop the background sim before tearing down globals — a detached thread
    // still running through std::exit touches destroyed state.
    if (g_sim.thread.joinable()) {
        g_sim.cancel = true;
        g_cancel_requested = true; // abort its in-flight LLM call
        if (g_sim.is_running()) nc_out("Waiting for background simulation to stop...\n");
        g_sim.thread.join();
    }

    save_settings();
    curl_global_cleanup();
    std::exit(0);
}

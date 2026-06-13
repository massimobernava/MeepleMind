// game_session.h — Persistent game state, sandbox Lua, background sim runner, panel display.
//
// Architecture:
//   g_game    — interactive game (main thread only, reset on every new game load)
//   g_sandbox — assistant's independent Lua sandbox (write/test scripts, analysis)
//   g_sim     — background batch simulation (own thread + own sol::state, writes JSONL)
//
// The design LLM accesses g_game via tools (load_game, game_state, eval_lua, game_next_turn…).
// The batch sim is completely independent: it never touches g_game.

#pragma once

#include <sol/sol.hpp>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include <sstream>
#include <algorithm>
#include <cstdio>

#ifdef _WIN32
  #include <windows.h>
#else
  #include <sys/ioctl.h>
  #include <unistd.h>
#endif

using nlohmann::json;

// ─── Panel display ───────────────────────────────────────────────────────────

namespace panels {

struct Panel {
    std::string title;
    std::string content;
};

inline int terminal_width() {
#ifndef _WIN32
    struct winsize w{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0 && w.ws_col > 0)
        return (int)w.ws_col;
#else
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi))
        return csbi.srWindow.Right - csbi.srWindow.Left + 1;
#endif
    return 80;
}

// Visible character width — strips ANSI escape sequences.
inline size_t vlen(const std::string& s) {
    size_t n = 0;
    bool esc = false;
    for (unsigned char c : s) {
        if (c == 0x1b) { esc = true; continue; }
        if (esc) { if (std::isalpha(c)) esc = false; continue; }
        if (c < 0x80 || c >= 0xC0) ++n;  // count UTF-8 leading bytes only
    }
    return n;
}

inline std::string pad_to(const std::string& s, int w) {
    int diff = w - (int)vlen(s);
    return diff > 0 ? s + std::string(diff, ' ') : s;
}

inline std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream ss(s);
    std::string line;
    while (std::getline(ss, line)) {
        // Strip trailing \r
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    return out;
}

// Build lines for one panel at given column width.
// Repeat a UTF-8 string n times
inline std::string rep(const std::string& s, int n) {
    std::string out;
    out.reserve(s.size() * (size_t)std::max(0, n));
    for (int i = 0; i < n; ++i) out += s;
    return out;
}

inline std::vector<std::string> panel_lines(const Panel& p, int col_w) {
    std::vector<std::string> out;

    // ┌─ Title ────...────┐
    std::string header = "┌─ " + p.title + " ";
    int fill = col_w - (int)vlen(header) - 1;  // -1 for closing ┐
    if (fill > 0) header += rep("─", fill);
    header += "┐";
    out.push_back(header);

    // │ content line │
    for (auto& l : split_lines(p.content))
        out.push_back("│ " + pad_to(l, col_w - 4) + " │");

    // └──────...──────┘
    out.push_back("└" + rep("─", col_w - 2) + "┘");
    return out;
}

// Render N panels. Side-by-side if ≥ 2 panels fit (min 28 chars each), stacked otherwise.
inline void render(const std::vector<Panel>& pv) {
    if (pv.empty()) return;
    int tw  = terminal_width();
    int n   = (int)pv.size();
    int col = (tw - n + 1) / n;          // equal-width columns
    bool side = (n >= 2) && (col >= 28);

    if (side) {
        std::vector<std::vector<std::string>> cols;
        int max_h = 0;
        for (auto& p : pv) {
            cols.push_back(panel_lines(p, col));
            max_h = std::max(max_h, (int)cols.back().size());
        }
        for (int row = 0; row < max_h; ++row) {
            for (int c = 0; c < n; ++c) {
                if (c) std::cout << " ";
                if (row < (int)cols[c].size())
                    std::cout << pad_to(cols[c][row], col);
                else
                    std::cout << std::string(col, ' ');
            }
            std::cout << "\n";
        }
    } else {
        int w = std::min(tw, 100);
        for (auto& p : pv)
            for (auto& l : panel_lines(p, w))
                std::cout << l << "\n";
    }
}

} // namespace panels

// ─── GameSession ─────────────────────────────────────────────────────────────

// Persistent interactive game state. Main thread only.
// Reset (destroy + recreate sol::state) every time a new game is loaded.
// Forward-declare Message so GameSession can hold history.
// (Message is defined in main.cpp; we use a minimal compatible struct here.)
struct GMessage { std::string role, content, player_id; };

struct GameSession {
    sol::state  lua;
    std::string script_name;
    std::string session_file;
    bool active      = false;
    bool game_over   = false;
    bool compat_mode = false;
    int  turn_num    = 0;
    std::string sys_prompt;
    std::vector<std::string> lua_player_ids;

    // Player config for this game session (set when the game is loaded/launched)
    struct PlayerSlot {
        std::string id;
        std::string provider_str;
        std::string model;
        std::string url;
        bool is_human = false;
    };
    std::vector<PlayerSlot> players;

    // Per-game LLM history (used by player LLMs)
    std::vector<GMessage> hist;

    // Reset to a clean Lua state. Called before loading a new game.
    void reset() {
        lua = sol::state{};
        script_name.clear();
        session_file.clear();
        active      = false;
        game_over   = false;
        compat_mode = false;
        turn_num    = 0;
        sys_prompt.clear();
        lua_player_ids.clear();
        players.clear();
        hist.clear();
    }

    // Returns serialized game state via get_state_snapshot(), or empty string.
    std::string snapshot() const {
        try {
            sol::protected_function f = lua["get_state_snapshot"];
            if (f.valid()) {
                auto r = f();
                if (r.valid()) return r.get<std::string>();
            }
        } catch (...) {}
        return "";
    }

    // Returns human-readable state via get_display_state(), or empty string.
    std::string display_state() const {
        try {
            sol::protected_function f = lua["get_display_state"];
            if (f.valid()) {
                auto r = f();
                if (r.valid()) return r.get<std::string>();
            }
        } catch (...) {}
        return "";
    }

    // Returns panels from get_display_panels() if present, else wraps display_state().
    std::vector<panels::Panel> display_panels() const {
        try {
            sol::protected_function f = lua["get_display_panels"];
            if (f.valid()) {
                auto r = f();
                if (r.valid()) {
                    sol::table t = r;
                    std::vector<panels::Panel> out;
                    for (size_t i = 1; i <= t.size(); ++i) {
                        sol::table p = t[i];
                        out.push_back({
                            p.get_or<std::string>("title",   "Panel"),
                            p.get_or<std::string>("content", "")
                        });
                    }
                    if (!out.empty()) return out;
                }
            }
        } catch (...) {}

        // Fallback: single panel from get_display_state
        std::string ds = display_state();
        if (!ds.empty()) return {{"Board", ds}};
        return {};
    }

    // Execute arbitrary Lua code in this game state. Returns {ok, output/error}.
    // The capturing print binding MUST be replaced before returning: it closes
    // over the stack-local `captured`, and the binding persists in the Lua
    // state — a later print() from game code would write through a dangling
    // reference.
    std::pair<bool,std::string> exec(const std::string& code) {
        std::string captured;
        lua.set_function("print", [&](sol::variadic_args va) {
            for (auto v : va) {
                if (v.is<std::string>())      captured += v.as<std::string>() + "\t";
                else if (v.is<int>())         captured += std::to_string(v.as<int>()) + "\t";
                else if (v.is<double>())      captured += std::to_string(v.as<double>()) + "\t";
                else                          captured += "(value)\t";
            }
            captured += "\n";
        });
        bool ok = true;
        std::string out;
        try {
            auto r = lua.script(code, sol::script_pass_on_error);
            if (!r.valid()) {
                sol::error e = r;
                ok = false; out = e.what();
            } else {
                out = captured;
            }
        } catch (const std::exception& e) {
            ok = false; out = e.what();
        }
        restore_safe_print(lua);
        return {ok, out};
    }

    // Rebind print to a stdout version with no captured locals.
    static void restore_safe_print(sol::state& L) {
        L.set_function("print", [](sol::variadic_args va) {
            for (auto v : va) {
                if (v.is<std::string>())  std::cout << v.as<std::string>() << " ";
                else if (v.is<int>())     std::cout << v.as<int>()         << " ";
                else if (v.is<double>())  std::cout << v.as<double>()      << " ";
            }
            std::cout << "\n";
        });
    }
};

// ─── SandboxSession ──────────────────────────────────────────────────────────

// Independent Lua sandbox for the design assistant.
// Write/test scripts, analyze JSONL, prototype functions — completely separate from g_game.
struct SandboxSession {
    sol::state lua;
    bool initialized = false;

    void init() {
        lua = sol::state{};
        lua.open_libraries(sol::lib::base, sol::lib::package,
                           sol::lib::string, sol::lib::table,
                           sol::lib::math,   sol::lib::os,
                           sol::lib::io);
        initialized = true;
    }

    // Same dangling-print hazard as GameSession::exec — restore before return.
    std::pair<bool,std::string> exec(const std::string& code) {
        if (!initialized) init();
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
        bool ok = true;
        std::string out;
        try {
            auto r = lua.script(code, sol::script_pass_on_error);
            if (!r.valid()) {
                sol::error e = r;
                ok = false; out = e.what();
            } else {
                out = captured;
            }
        } catch (const std::exception& e) {
            ok = false; out = e.what();
        }
        GameSession::restore_safe_print(lua);
        return {ok, out};
    }
};

// ─── SimRunner ───────────────────────────────────────────────────────────────

// Manages a background batch simulation thread (AI vs AI, N games).
// Uses its OWN local sol::state inside the thread — never touches g_game.
// Thread safety: only the atomic fields are accessed from the main thread.
struct SimRunner {
    std::atomic<bool> running{false};
    std::atomic<bool> cancel{false};   // sim-specific cancel — separate from g_cancel_requested
    std::atomic<int>  games_done{0};
    std::atomic<int>  games_total{0};
    std::string       session_file;   // set before thread launch; read-only after
    std::string       script;         // read-only after thread launch
    std::thread       thread;

    ~SimRunner() {
        if (thread.joinable()) thread.detach();
    }

    bool is_running() const { return running.load(); }

    std::string status() const {
        if (!running.load() && games_done.load() == 0)
            return "No simulation running.";
        int done  = games_done.load();
        int total = games_total.load();
        bool run  = running.load();
        std::string s = run ? "Running: " : "Completed: ";
        s += script + "  " + std::to_string(done) + "/" + std::to_string(total) + " games";
        if (!session_file.empty()) s += "  log=" + session_file;
        return s;
    }
};

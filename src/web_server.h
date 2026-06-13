#pragma once
// MeepleMind web state — message queue, job queue, approval flow.
// No Crow dependency here; routes are set up in main.cpp.

#include <nlohmann/json.hpp>
#include <deque>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <string>
#include <memory>
#include <optional>
#include <regex>

using nlohmann::json;

// ─── ANSI strip ─────────────────────────────────────────────────────────────

static std::string strip_ansi(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '\033' && i + 1 < s.size() && s[i+1] == '[') {
            i += 2;
            while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == ';')) ++i;
            if (i < s.size()) ++i; // skip final letter
        } else {
            out += s[i++];
        }
    }
    return out;
}

// ─── Message ─────────────────────────────────────────────────────────────────

struct WebMsg {
    int         seq      = 0;
    std::string type;    // "chat", "game_log", "game_title", "approval", "input_request"
    std::string text;    // ANSI-stripped
    bool        is_error = false;
    std::string agent;   // "ORCHESTRATOR", "MECHANIC", etc. — empty for system/user
};

// ─── Pending approval / input ─────────────────────────────────────────────────

struct PendingApproval {
    std::string description;
    std::string text_result;          // filled by resolve_input
    std::optional<bool> result;       // filled by resolve_approval
    std::mutex mtx;
    std::condition_variable cv;
};

// ─── WebState ─────────────────────────────────────────────────────────────────

struct WebState {
    // Output messages
    std::deque<WebMsg>  messages;
    std::mutex          msg_mtx;
    std::atomic<int>    next_seq{1};

    // Input jobs: (type, text) — type is "chat" or "game"
    std::queue<std::pair<std::string,std::string>> jobs;
    std::mutex          job_mtx;
    std::condition_variable job_cv;

    // Flags
    std::atomic<bool> processing{false};
    std::atomic<bool> running{true};

    // Game panel state
    std::string       game_board;
    bool              game_board_html = false;
    std::string       game_board_renderer_js; // cached for late-joining browsers
    std::string       game_panels_json;       // structured subpanels [{title,content}] — guarded by game_mtx
    std::string       game_title;
    std::atomic<bool> game_visible{false};
    std::atomic<bool> game_doc_mode{false}; // true when showing a document (hides move input)

    // Analysis dashboard state
    std::string       analysis_json;          // last /analyze result as JSON — guarded by game_mtx
    std::atomic<bool> analysis_visible{false};
    std::string       current_doc_path;     // guarded by game_mtx — touched by Crow threads AND main thread
    std::mutex        game_mtx;

    // current_doc_path accessors — Crow routes (/api/close_panel, /api/refresh_doc)
    // and the main thread both touch it; never access the field directly.
    void set_doc_path(const std::string& p) {
        std::lock_guard<std::mutex> lk(game_mtx);
        current_doc_path = p;
    }
    std::string get_doc_path() {
        std::lock_guard<std::mutex> lk(game_mtx);
        return current_doc_path;
    }

    // Approval / input request
    std::shared_ptr<PendingApproval> pending;
    std::mutex pending_mtx;

    // ── push helpers ──────────────────────────────────────────────────────────

    void push(const std::string& type, const std::string& text,
              bool is_error = false, const std::string& agent = "") {
        std::lock_guard<std::mutex> lk(msg_mtx);
        WebMsg m;
        m.seq      = next_seq++;
        m.type     = type;
        m.text     = strip_ansi(text);
        m.is_error = is_error;
        m.agent    = agent;
        messages.push_back(std::move(m));
        if (messages.size() > 3000) messages.pop_front();
    }

    void push_chat(const std::string& text, bool is_error = false,
                   const std::string& agent = "system") {
        push("chat", text, is_error, agent);
    }

    void push_game_log(const std::string& text) {
        push("game_log", text, false, "game");
    }

    void set_board(const std::string& content) {
        std::lock_guard<std::mutex> lk(game_mtx);
        game_board      = strip_ansi(content);
        game_board_html = false;
        game_panels_json.clear();
    }

    void set_board_html(const std::string& html) {
        std::lock_guard<std::mutex> lk(game_mtx);
        game_board      = html;
        game_board_html = true;
        game_panels_json.clear();
    }

    // Structured subpanels (from Lua get_display_panels). flat_raw is the
    // flattened text fallback used by the board renderer and raw display.
    void set_board_panels(const std::string& panels_json, const std::string& flat_raw) {
        std::lock_guard<std::mutex> lk(game_mtx);
        game_board       = strip_ansi(flat_raw);
        game_board_html  = false;
        game_panels_json = panels_json;
    }

    // Analysis dashboard — store JSON + signal browsers (they fetch /api/analysis).
    void set_analysis(const std::string& j) {
        {
            std::lock_guard<std::mutex> lk(game_mtx);
            analysis_json = j;
        }
        analysis_visible = true;
        push("analysis", ""); // payload fetched via /api/analysis
    }

    std::string get_analysis() {
        std::lock_guard<std::mutex> lk(game_mtx);
        return analysis_json;
    }

    // Send JS renderer function to browser (once); applied client-side on every update.
    // Empty string clears the renderer.
    void set_board_renderer(const std::string& js) {
        {
            std::lock_guard<std::mutex> lk(game_mtx);
            game_board_renderer_js = js;
            game_board_html        = false; // raw from now, renderer handles display
        }
        push("board_renderer", js); // delivered via poll, browser evals it
    }

    void clear_board_renderer() {
        set_board_renderer("");
    }

    void set_title(const std::string& title) {
        {
            std::lock_guard<std::mutex> lk(game_mtx);
            game_title = strip_ansi(title);
        }
        push("game_title", strip_ansi(title));
    }

    // ── job queue ─────────────────────────────────────────────────────────────

    void push_job(const std::string& type, const std::string& input) {
        {
            std::lock_guard<std::mutex> lk(job_mtx);
            jobs.push({type, input});
        }
        job_cv.notify_one();
    }

    bool wait_job(std::string& out_type, std::string& out_input) {
        std::unique_lock<std::mutex> lk(job_mtx);
        job_cv.wait(lk, [&]{ return !jobs.empty() || !running; });
        if (!running && jobs.empty()) return false;
        out_type  = jobs.front().first;
        out_input = jobs.front().second;
        jobs.pop();
        return true;
    }

    // ── approval ──────────────────────────────────────────────────────────────

    bool wait_approval(const std::string& description) {
        auto ap = std::make_shared<PendingApproval>();
        ap->description = description;
        {
            std::lock_guard<std::mutex> lk(pending_mtx);
            pending = ap;
        }
        push("approval", description);
        processing = false; // not "thinking" while waiting for approval
        std::unique_lock<std::mutex> lk(ap->mtx);
        ap->cv.wait(lk, [&]{ return ap->result.has_value(); });
        processing = true;  // resume after approval
        {
            std::lock_guard<std::mutex> l2(pending_mtx);
            pending.reset();
        }
        return *ap->result;
    }

    void resolve_approval(bool approved) {
        std::lock_guard<std::mutex> lk(pending_mtx);
        if (!pending) return;
        {
            std::lock_guard<std::mutex> l2(pending->mtx);
            pending->result = approved;
        }
        pending->cv.notify_one();
    }

    // ── text input request ────────────────────────────────────────────────────

    std::string wait_input(const std::string& question) {
        auto ap = std::make_shared<PendingApproval>();
        ap->description = question;
        {
            std::lock_guard<std::mutex> lk(pending_mtx);
            pending = ap;
        }
        push("input_request", question);
        processing = false; // not "thinking" while waiting for human
        std::unique_lock<std::mutex> lk(ap->mtx);
        ap->cv.wait(lk, [&]{ return ap->result.has_value(); });
        processing = true;  // resume thinking after input received
        std::string result = ap->text_result;
        {
            std::lock_guard<std::mutex> l2(pending_mtx);
            pending.reset();
        }
        return result;
    }

    void resolve_input(const std::string& text) {
        std::lock_guard<std::mutex> lk(pending_mtx);
        if (!pending) return;
        {
            std::lock_guard<std::mutex> l2(pending->mtx);
            pending->text_result = text;
            pending->result = true;
        }
        pending->cv.notify_one();
    }

    // ── poll response JSON ────────────────────────────────────────────────────

    std::string poll_json(int since) {
        json arr = json::array();
        {
            std::lock_guard<std::mutex> lk(msg_mtx);
            for (auto& m : messages) {
                if (m.seq <= since) continue;
                json obj;
                obj["seq"]      = m.seq;
                obj["type"]     = m.type;
                obj["text"]     = m.text;
                obj["is_error"] = m.is_error;
                obj["agent"]    = m.agent;
                arr.push_back(std::move(obj));
            }
        }
        bool has_pending = false;
        std::string pd;
        {
            std::lock_guard<std::mutex> lk(pending_mtx);
            if (pending && !pending->result.has_value()) {
                has_pending = true;
                pd = pending->description;
            }
        }
        json res;
        res["messages"]     = arr;
        res["processing"]   = (bool)processing;
        res["game_visible"]    = (bool)game_visible;
        res["doc_mode"]        = (bool)game_doc_mode;
        res["analysis_visible"] = (bool)analysis_visible;
        res["approval_pending"] = has_pending;
        if (has_pending) res["approval_description"] = pd;
        return res.dump();
    }

    std::string game_state_json() {
        std::lock_guard<std::mutex> lk(game_mtx);
        json res;
        res["board"]      = game_board;
        res["board_html"] = game_board_html;
        res["renderer"]   = game_board_renderer_js; // for late-joining browsers
        res["title"]      = game_title;
        res["visible"]    = (bool)game_visible;
        res["panels"]     = json::array();
        if (!game_panels_json.empty()) {
            try { res["panels"] = json::parse(game_panels_json); } catch (...) {}
        }
        return res.dump();
    }
};

WebState g_web;

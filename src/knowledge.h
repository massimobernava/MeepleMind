// knowledge.h — BM25 keyword search over boardgame_knowledge.jsonl
// No external deps: uses nlohmann/json (already in vendor/).

#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <cctype>

#include <nlohmann/json.hpp>
using nlohmann::json;

namespace kb {

struct Entry {
    std::string id;
    std::string title;      // English
    std::string title_it;   // Italian original
    std::string content;
    std::string source;
    std::string url;
};

// ── Tokenizer ────────────────────────────────────────────────────────────────

static const std::unordered_map<std::string,bool> STOPWORDS = {
    {"a",1},{"an",1},{"the",1},{"of",1},{"in",1},{"to",1},{"and",1},{"or",1},
    {"is",1},{"are",1},{"was",1},{"be",1},{"by",1},{"for",1},{"on",1},{"at",1},
    {"it",1},{"as",1},{"with",1},{"from",1},{"that",1},{"this",1},{"can",1},
    {"which",1},{"where",1},{"when",1},{"how",1},{"what",1},{"who",1},{"not",1},
    {"has",1},{"have",1},{"also",1},{"its",1},{"their",1},{"they",1},{"them",1},
    {"all",1},{"each",1},{"may",1},{"more",1},{"one",1},{"two",1},{"eg",1},
};

inline std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c){ return std::tolower(c); });
    return s;
}

inline std::vector<std::string> tokenize(const std::string& text) {
    std::vector<std::string> tokens;
    std::string tok;
    for (unsigned char c : text) {
        if (std::isalnum(c)) {
            tok += std::tolower(c);
        } else if (!tok.empty()) {
            if (tok.size() >= 2 && !STOPWORDS.count(tok))
                tokens.push_back(tok);
            tok.clear();
        }
    }
    if (tok.size() >= 2 && !STOPWORDS.count(tok))
        tokens.push_back(tok);
    return tokens;
}

// ── BM25 ─────────────────────────────────────────────────────────────────────

struct Index {
    std::vector<Entry> entries;

    // doc_freqs[term] = number of documents containing term
    std::unordered_map<std::string,int> doc_freq;

    // per-doc token frequency: tf[doc_idx][term]
    std::vector<std::unordered_map<std::string,int>> tf;

    // per-doc length (title weighted 3x)
    std::vector<int> doc_len;
    double avg_doc_len = 0;

    void build(std::vector<Entry> src) {
        entries = std::move(src);
        int N = (int)entries.size();
        tf.resize(N);
        doc_len.resize(N);

        for (int i = 0; i < N; ++i) {
            // Title tokens weighted 3x (repeated in document for BM25)
            std::string doc_text;
            auto title_toks = tokenize(entries[i].title);
            for (auto& t : title_toks) {
                doc_text += t + " " + t + " " + t + " ";
            }
            doc_text += entries[i].content;

            auto toks = tokenize(doc_text);
            doc_len[i] = (int)toks.size();
            for (auto& t : toks) tf[i][t]++;

            // doc_freq: count unique terms per doc
            std::unordered_set<std::string> seen;
            for (auto& t : toks) {
                if (seen.insert(t).second) doc_freq[t]++;
            }
        }
        double sum = 0;
        for (int l : doc_len) sum += l;
        avg_doc_len = sum / std::max(1, N);
    }

    // BM25 score, k1=1.5, b=0.75
    std::vector<std::pair<float,int>> search(const std::string& query, int top_k = 5) const {
        int N = (int)entries.size();
        auto qtoks = tokenize(query);
        if (qtoks.empty() || N == 0) return {};

        const double k1 = 1.5, b = 0.75;
        std::vector<double> scores(N, 0.0);

        for (auto& qterm : qtoks) {
            auto dfit = doc_freq.find(qterm);
            if (dfit == doc_freq.end()) continue;
            double idf = std::log((N - dfit->second + 0.5) / (dfit->second + 0.5) + 1.0);
            for (int i = 0; i < N; ++i) {
                auto tfit = tf[i].find(qterm);
                if (tfit == tf[i].end()) continue;
                double freq = tfit->second;
                double norm = freq * (k1 + 1.0)
                            / (freq + k1 * (1.0 - b + b * doc_len[i] / avg_doc_len));
                scores[i] += idf * norm;
            }
        }

        std::vector<std::pair<float,int>> ranked;
        for (int i = 0; i < N; ++i)
            if (scores[i] > 0) ranked.push_back({(float)scores[i], i});

        std::sort(ranked.begin(), ranked.end(),
                  [](const auto& a, const auto& b){ return a.first > b.first; });
        if ((int)ranked.size() > top_k) ranked.resize(top_k);
        return ranked;
    }
};

// ── Loader ───────────────────────────────────────────────────────────────────

// Load JSONL; returns empty vector on file-not-found (silent).
inline std::vector<Entry> load_jsonl(const std::string& path) {
    std::vector<Entry> out;
    std::ifstream f(path);
    if (!f.is_open()) return out;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        try {
            auto j = json::parse(line);
            Entry e;
            e.id       = j.value("id", "");
            e.title    = j.value("title", "");
            e.title_it = j.value("title_it", "");
            e.content  = j.value("content", "");
            e.source   = j.value("source", "");
            e.url      = j.value("url", "");
            if (!e.title.empty() || !e.content.empty())
                out.push_back(std::move(e));
        } catch (...) {}
    }
    return out;
}

// Singleton index — built once on first query.
inline Index& get_index(const std::string& path = "") {
    static Index idx;
    static bool loaded = false;
    static std::string loaded_path;
    if (!loaded || (!path.empty() && path != loaded_path)) {
        auto entries = load_jsonl(path.empty() ? loaded_path : path);
        idx.build(std::move(entries));
        loaded = true;
        if (!path.empty()) loaded_path = path;
    }
    return idx;
}

// ── Format results for LLM injection ─────────────────────────────────────────

// Returns a context block to prepend to the MECHANIC agent prompt.
// Returns empty string if no results or KB not loaded.
inline std::string query_context(const std::string& kb_path,
                                  const std::string& query,
                                  int top_k = 4,
                                  float min_score = 0.5f) {
    auto& idx = get_index(kb_path);
    if (idx.entries.empty()) return "";

    auto hits = idx.search(query, top_k);
    if (hits.empty() || hits[0].first < min_score) return "";

    std::string ctx = "## Relevant board game knowledge\n";
    for (auto& [score, i] : hits) {
        if (score < min_score) break;
        const auto& e = idx.entries[i];
        ctx += "\n**" + e.title + "**";
        if (!e.title_it.empty() && e.title_it != e.title)
            ctx += " *(IT: " + e.title_it + ")*";
        ctx += "\n" + e.content + "\n";
    }
    ctx += "\n---\n\n";
    return ctx;
}

} // namespace kb

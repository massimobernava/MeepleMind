// Cancellation flag — set by /api/cancel, checked by curl progress callback
static std::atomic<bool> g_cancel_requested{false};
static int curl_cancel_cb(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return g_cancel_requested.load() ? 1 : 0;
}

// curl_easy_init with CURLOPT_NOSIGNAL (safe for signal-sensitive environments)
static inline CURL* make_curl() {
    CURL* c = curl_easy_init();
    if (c) {
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, curl_cancel_cb);
    }
    return c;
}

// Logging callback — wired to dlog() by main() after dlog is defined
static std::function<void(const std::string&, const std::string&)> g_llm_log;
static inline void llm_log(const std::string& cat, const std::string& msg) {
    if (g_llm_log) g_llm_log(cat, msg);
}

// Sanitize string for single-line log output: replace \r\n with spaces
static inline std::string log_sanitize(const std::string& s, size_t max_len = 800) {
    std::string out;
    out.reserve(std::min(s.size(), max_len));
    for (size_t i = 0; i < s.size() && i < max_len; ++i) {
        char c = s[i];
        if (c == '\n' || c == '\r') out += ' ';
        else out += c;
    }
    if (s.size() > max_len) out += "...[+" + std::to_string(s.size() - max_len) + "b]";
    return out;
}

// base_url: per-call endpoint. Never mutate the ollama_baseUrl global here —
// this function runs concurrently on the main thread and the batch sim thread.
std::string ollama_query(const std::string& system,
                         const std::vector<Message>& history,
                         const std::string& prompt,
                         const std::string& format,
                         const std::string& model,
                         const std::string& base_url) {

    Ollama client(base_url);
    client.setReadTimeout(300);

    ollama::messages messages;

    // 1. System Prompt
    if (!system.empty()) {
        messages.push_back(ollama::message("system", system));
    }

    // 2. Chat History
    for (const auto& msg : history) {
        messages.push_back(ollama::message(msg.role, msg.content));
    }

    // 3. Current User Prompt
    if (!prompt.empty()) {
        messages.push_back(ollama::message("user", prompt));
    }

    std::string ret;
    try {
        ollama::request request(ollama::message_type::chat);

        request["model"] = model;
        request["messages"] = messages.to_json();
        request["stream"] = false;
        
        request["options"]["temperature"] = 0.1;

        if (!format.empty()) {
            // Using standard std::exception catch will also handle json::parse_error here
            request["format"] = json::parse(format); 
        }

        ret = client.chat(request);

    } catch (const std::exception& e) {
        // Catches BOTH ollama::exception and nlohmann::json exceptions
        std::cerr << "[OLLAMA ERROR] " << e.what() << "\n";
        return "{\"error\": \"Ollama request failed\"}";
    }

    return ret;
}

size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    ((std::string*)userp)->append((char*)contents, size * nmemb);
    return size * nmemb;
}

std::string makePostRequest(const std::string& url, const json& body) {
    CURL* curl = make_curl();
    std::string readBuffer;

    if (curl) {
        std::string jsonStr = body.dump();
        struct curl_slist* headers = NULL;
        headers = curl_slist_append(headers, "Content-Type: application/json");

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonStr.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &readBuffer);

        CURLcode res = curl_easy_perform(curl);
        if (res != CURLE_OK) {
            std::cerr << "[CURL ERROR] " << curl_easy_strerror(res) << std::endl;
        }

        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);
    }
    return readBuffer;
}

std::string gemini_query(const std::string& system, 
                         const std::vector<Message>& history, 
                         const std::string& prompt, 
                         const std::string& format,
                         const std::string& model) {
    
    std::string url = gemini_baseUrl + model + ":generateContent?key=" + gemini_key;
    json body;
    
    // 1. System instructions
    if (!system.empty()) {
        body["system_instruction"]["parts"]["text"] = system;
    }

    // 2. Chat history and current prompt
    json contents = json::array();
    for (const auto& msg : history) {
        std::string role = (msg.role == "assistant") ? "model" : msg.role;
        contents.push_back({
            {"role", role},
            {"parts", {{{"text", msg.content}}}}
        });
    }
    if (!prompt.empty()) {
        contents.push_back({
            {"role", "user"},
            {"parts", {{{"text", prompt}}}}
        });
    }
    body["contents"] = contents;

    // 3. Structured output (JSON Schema)
    if (!format.empty()) {
        body["generationConfig"]["response_mime_type"] = "application/json";
        try {
            body["generationConfig"]["response_schema"] = json::parse(format);
        } catch (const std::exception& e) {
            std::cerr << "[WARNING] Format string is not a valid JSON Schema: " << e.what() << "\n";
        }
    }

    // 4. Perform the HTTP request
    std::string response = makePostRequest(url, body);
    
    // 5. Safely parse the response
    try {
        auto jRes = json::parse(response);
        
        // Handle successful response
        if (jRes.contains("candidates") && !jRes["candidates"].empty()) {
            auto& parts = jRes["candidates"][0]["content"]["parts"];
            if (!parts.empty() && parts[0].contains("text")) {
                return parts[0]["text"].get<std::string>();
            }
        } 
        // Handle API-level errors (e.g., quota exceeded, bad request)
        else if (jRes.contains("error")) {
            std::cerr << "[GEMINI API ERROR] " << jRes["error"].dump() << "\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "[GEMINI PARSE ERROR] " << e.what() << "\nRaw Response: " << response << "\n";
        return "{\"error\": \"Parse failed\"}";
    }
    
    return response;
}

// base_url: per-call endpoint (no global mutation — see ollama_query note).
std::string openai_query(const std::string& system,
                         const std::vector<Message>& history,
                         const std::string& prompt,
                         const std::string& format,
                         const std::string& model,
                         const std::string& base_url) {
    json body;
    body["model"] = model;

    json messages = json::array();
    if (!system.empty()) {
        messages.push_back({{"role", "system"}, {"content", system}});
    }
    for (const auto& msg : history) {
        messages.push_back({{"role", msg.role}, {"content", msg.content}});
    }
    if (!prompt.empty()) {
        messages.push_back({{"role", "user"}, {"content", prompt}});
    }
    body["messages"] = messages;

    if (!format.empty()) {
        try {
            body["response_format"] = {
                {"type", "json_schema"},
                {"json_schema", {
                    {"name", "response"},
                    {"strict", true},
                    {"schema", json::parse(format)}
                }}
            };
        } catch (const std::exception& e) {
            std::cerr << "[WARNING] OpenAI format is not a valid JSON Schema: " << e.what() << "\n";
        }
    }

    std::string readBuffer;
    CURL* curl = make_curl();
    
    if (curl) {
        std::string jsonStr = body.dump();
        struct curl_slist* headers = NULL;
        
        headers = curl_slist_append(headers, "Content-Type: application/json");
        std::string auth = "Authorization: Bearer " + openai_api_key;
        headers = curl_slist_append(headers, auth.c_str());

        curl_easy_setopt(curl, CURLOPT_URL, base_url.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonStr.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &readBuffer);

        CURLcode res = curl_easy_perform(curl);
        if (res != CURLE_OK) {
            std::cerr << "[CURL ERROR] " << curl_easy_strerror(res) << "\n";
        }

        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);
    }

    try {
        if (!readBuffer.empty()) {
            auto jRes = json::parse(readBuffer);
            if (jRes.contains("choices") && !jRes["choices"].empty()) {
                return jRes["choices"][0]["message"]["content"].get<std::string>();
            } else if (jRes.contains("error")) {
                std::cerr << "[OPENAI API ERROR] " << jRes["error"].dump() << "\n";
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[OPENAI PARSE ERROR] " << e.what() << "\nRaw Response: " << readBuffer << "\n";
        return "{\"error\": \"Parse failed\"}";
    }

    return readBuffer;
}

std::string claude_query(const std::string& system,
                         const std::vector<Message>& history,
                         const std::string& prompt,
                         const std::string& format,
                         const std::string& model) {
    json body;
    body["model"]      = model;
    body["max_tokens"] = 4096; // sim players emit long structured moves; 1024 truncated JSON mid-field

    // 1. System prompt — separate field, not inside the messages array
    if (!system.empty()) {
        body["system"] = system;
    }

    // 2. Chat history + current prompt
    // NOTE: Claude requires strict user/assistant alternation.
    // "system" role messages in history (e.g. human moves) must be
    // normalised to "user" to avoid a 400 error.
    json messages = json::array();
    for (const auto& msg : history) {
        std::string role = msg.role;
        if (role == "system") role = "user"; // normalise
        messages.push_back({{"role", role}, {"content", msg.content}});
    }
    if (!prompt.empty()) {
        messages.push_back({{"role", "user"}, {"content", prompt}});
    }
    body["messages"] = messages;

    // 3. Structured output (JSON Schema via beta header)
    if (!format.empty()) {
        try {
            body["output_format"] = {
                {"type", "json_schema"},
                {"schema", json::parse(format)}
            };
        } catch (const std::exception& e) {
            std::cerr << "[WARNING] Claude format is not a valid JSON Schema: " << e.what() << "\n";
        }
    }

    // 4. HTTP request — note different auth header vs OpenAI
    std::string readBuffer;
    CURL* curl = make_curl();

    if (curl) {
        std::string jsonStr = body.dump();
        struct curl_slist* headers = NULL;

        headers = curl_slist_append(headers, "Content-Type: application/json");
        std::string auth = "x-api-key: " + claude_api_key; // different from OpenAI Bearer token
        headers = curl_slist_append(headers, auth.c_str());
        headers = curl_slist_append(headers, "anthropic-version: 2023-06-01");
        headers = curl_slist_append(headers, "anthropic-beta: structured-outputs-2025-11-13");

        curl_easy_setopt(curl, CURLOPT_URL, claude_baseUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonStr.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &readBuffer);

        CURLcode res = curl_easy_perform(curl);
        if (res != CURLE_OK) {
            std::cerr << "[CURL ERROR] " << curl_easy_strerror(res) << "\n";
        }

        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);
    }

    // 5. Parse response — different structure from OpenAI:
    //    Claude: response.content[0].text
    //    OpenAI: response.choices[0].message.content
    try {
        if (!readBuffer.empty()) {
            auto jRes = json::parse(readBuffer);
            if (jRes.contains("content") && !jRes["content"].empty()) {
                return jRes["content"][0]["text"].get<std::string>();
            } else if (jRes.contains("error")) {
                std::cerr << "[CLAUDE API ERROR] " << jRes["error"].dump() << "\n";
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[CLAUDE PARSE ERROR] " << e.what() << "\nRaw Response: " << readBuffer << "\n";
        return "{\"error\": \"Parse failed\"}";
    }

    return readBuffer;
}

std::string openrouter_query(const std::string& system,
                             const std::vector<Message>& history,
                             const std::string& prompt,
                             const std::string& format,
                             const std::string& model) {
    json body;
    body["model"] = model; // e.g. "qwen/qwen3-32b", "google/gemini-flash-1.5"

    json messages = json::array();
    if (!system.empty()) {
        messages.push_back({{"role", "system"}, {"content", system}});
    }
    for (const auto& msg : history) {
        messages.push_back({{"role", msg.role}, {"content", msg.content}});
    }
    if (!prompt.empty()) {
        messages.push_back({{"role", "user"}, {"content", prompt}});
    }
    body["messages"] = messages;

    // Structured output — same schema format as OpenAI
    if (!format.empty()) {
        try {
            body["response_format"] = {
                {"type", "json_schema"},
                {"json_schema", {
                    {"name", "response"},
                    {"strict", true},
                    {"schema", json::parse(format)}
                }}
            };
        } catch (const std::exception& e) {
            std::cerr << "[WARNING] OpenRouter format is not a valid JSON Schema: " << e.what() << "\n";
        }
    }

    std::string readBuffer;
    CURL* curl = make_curl();

    if (curl) {
        std::string jsonStr = body.dump();
        struct curl_slist* headers = NULL;

        headers = curl_slist_append(headers, "Content-Type: application/json");
        std::string auth = "Authorization: Bearer " + openrouter_api_key;
        headers = curl_slist_append(headers, auth.c_str());

        // Optional: identifies your app on openrouter.ai stats
        if (!openrouter_app_url.empty()) {
            std::string referer = "HTTP-Referer: " + openrouter_app_url;
            headers = curl_slist_append(headers, referer.c_str());
        }
        if (!openrouter_app_title.empty()) {
            std::string title = "X-Title: " + openrouter_app_title;
            headers = curl_slist_append(headers, title.c_str());
        }

        curl_easy_setopt(curl, CURLOPT_URL, openrouter_baseUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonStr.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &readBuffer);

        CURLcode res = curl_easy_perform(curl);
        if (res != CURLE_OK) {
            std::cerr << "[CURL ERROR] " << curl_easy_strerror(res) << "\n";
        }

        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);
    }

    // Response structure is identical to OpenAI
    try {
        if (!readBuffer.empty()) {
            auto jRes = json::parse(readBuffer);
            if (jRes.contains("choices") && !jRes["choices"].empty()) {
                return jRes["choices"][0]["message"]["content"].get<std::string>();
            } else if (jRes.contains("error")) {
                std::cerr << "[OPENROUTER API ERROR] " << jRes["error"].dump() << "\n";
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[OPENROUTER PARSE ERROR] " << e.what() << "\nRaw Response: " << readBuffer << "\n";
        return "{\"error\": \"Parse failed\"}";
    }

    return readBuffer;
}

// ===========================================================================
// TOOL CALLING SUPPORT
// ===========================================================================

struct ToolDef {
    std::string name;
    std::string description;
    std::string params_schema;  // JSON Schema string
};

// Tool loop for OpenAI-compatible endpoints (OpenAI, OpenRouter, Ollama w/ tools).
// Sends prompt + tool definitions, executes any tool_calls via executor(), loops until
// the model produces a terminal (non-tool) response or max_iter is reached.
static std::string openai_tool_loop(
        const std::string& base_url,
        const std::string& api_key,
        const std::string& model,
        const std::string& system,
        const std::vector<Message>& history,
        const std::string& user_prompt,
        const std::vector<ToolDef>& tools,
        std::function<std::string(const std::string&, const std::string&)> executor,
        int max_iter = 8)
{
    json jtools = json::array();
    for (auto& td : tools) {
        json params;
        try { params = json::parse(td.params_schema); }
        catch (...) { params = {{"type","object"},{"properties",json::object()}}; }
        jtools.push_back({{"type","function"},{"function",{
            {"name",td.name},{"description",td.description},{"parameters",params}
        }}});
    }

    json messages = json::array();
    if (!system.empty())
        messages.push_back({{"role","system"},{"content",system}});
    for (auto& m : history)
        messages.push_back({{"role",m.role},{"content",m.content}});
    if (!user_prompt.empty())
        messages.push_back({{"role","user"},{"content",user_prompt}});

    llm_log("openai_loop", "START model=" + model + " url=" + base_url + " msgs=" + std::to_string(messages.size()) + " tools=" + std::to_string(jtools.size()));

    for (int iter = 0; iter < max_iter; ++iter) {
        bool force_final = (iter == max_iter - 1);
        json body;
        body["model"]    = model;
        body["messages"] = messages;
        // tools must stay in the body even on the forced-final iteration:
        // OpenAI rejects tool_choice without tools, and prior tool_calls in
        // history require their definitions to remain valid.
        body["tools"]       = jtools;
        body["tool_choice"] = force_final ? "none" : "auto";

        std::string readBuffer;
        CURL* curl = make_curl();
        if (!curl) {
            llm_log("openai_loop_err", "iter=" + std::to_string(iter) + " curl init failed");
            return "{\"error\":\"curl init failed\"}";
        }

        std::string jsonStr = body.dump();
        llm_log("openai_loop", "iter=" + std::to_string(iter) + " body=" + std::to_string(jsonStr.size()) + "b msgs=" + std::to_string(messages.size()));

        struct curl_slist* hdrs = nullptr;
        hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
        if (!api_key.empty()) {
            std::string auth = "Authorization: Bearer " + api_key;
            hdrs = curl_slist_append(hdrs, auth.c_str());
        }
        curl_easy_setopt(curl, CURLOPT_URL,           base_url.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS,    jsonStr.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER,    hdrs);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA,     &readBuffer);
        CURLcode rc = curl_easy_perform(curl);
        curl_slist_free_all(hdrs);
        curl_easy_cleanup(curl);

        if (rc != CURLE_OK) {
            if (g_cancel_requested.load()) {
                llm_log("openai_loop", "iter=" + std::to_string(iter) + " CANCELLED by user");
                return "{\"error\":\"cancelled\"}";
            }
            llm_log("openai_loop_err", "iter=" + std::to_string(iter) + " curl=" + curl_easy_strerror(rc));
            return "{\"error\":\"curl failed\"}";
        }

        llm_log("openai_loop", "iter=" + std::to_string(iter) + " resp=" + std::to_string(readBuffer.size()) + "b raw=" + log_sanitize(readBuffer));

        try {
            auto jRes = json::parse(readBuffer);
            if (jRes.contains("error")) {
                std::string err = jRes["error"].dump();
                llm_log("openai_loop_err", "iter=" + std::to_string(iter) + " API error: " + err);
                std::cerr << "[TOOL LOOP API] " << err << "\n";
                return "{\"error\":\"api error\"}";
            }
            if (!jRes.contains("choices") || jRes["choices"].empty()) {
                llm_log("openai_loop_err", "iter=" + std::to_string(iter) + " no choices, raw=" + log_sanitize(readBuffer));
                return "{\"error\":\"no choices\"}";
            }

            auto& choice = jRes["choices"][0];
            auto& msg    = choice["message"];

            // Strip provider-specific fields (reasoning_details, refusal, reasoning, etc.)
            // before adding to history — some providers (Google via OpenRouter) reject them on resend
            {
                json clean = {{"role", msg.value("role","assistant")}};
                if (msg.contains("content") && !msg["content"].is_null())
                    clean["content"] = msg["content"];
                else
                    clean["content"] = nullptr;
                if (msg.contains("tool_calls") && msg["tool_calls"].is_array())
                    clean["tool_calls"] = msg["tool_calls"];
                messages.push_back(clean);
            }

            if (msg.contains("tool_calls") && msg["tool_calls"].is_array() && !msg["tool_calls"].empty()) {
                for (auto& tc : msg["tool_calls"]) {
                    if (!tc.contains("function") || tc["function"].is_null()) continue;
                    auto& fn = tc["function"];
                    std::string tc_id   = tc.value("id", "");
                    std::string fn_name = fn.contains("name") && fn["name"].is_string()
                                         ? fn["name"].get<std::string>() : "";
                    std::string fn_args = fn.contains("arguments") && fn["arguments"].is_string()
                                         ? fn["arguments"].get<std::string>() : "{}";
                    llm_log("openai_tool_call", "iter=" + std::to_string(iter) + " fn=" + fn_name + " args=" + fn_args);
                    std::string result  = executor(fn_name, fn_args);
                    llm_log("openai_tool_result", "fn=" + fn_name + " result=" + result.substr(0, 500));
                    messages.push_back({
                        {"role","tool"},{"tool_call_id",tc_id},{"content",result}
                    });
                }
            } else {
                std::string resp = (msg.contains("content") && msg["content"].is_string())
                                   ? msg["content"].get<std::string>() : "";
                llm_log("openai_loop", "DONE iter=" + std::to_string(iter) + " resp_len=" + std::to_string(resp.size()) + " preview=" + resp.substr(0, 200));
                return resp;
            }
        } catch (const std::exception& e) {
            llm_log("openai_loop_err", "iter=" + std::to_string(iter) + " parse: " + std::string(e.what()) + " raw=" + log_sanitize(readBuffer));
            std::cerr << "[TOOL LOOP PARSE] " << e.what() << "\n";
            return "{\"error\":\"parse failed\"}";
        }
    }
    llm_log("openai_loop_err", "max iterations reached (" + std::to_string(max_iter) + ")");
    return "{\"error\":\"max iterations\"}";
}

// Tool loop for Anthropic Claude (tool_use / tool_result message format).
static std::string claude_tool_loop(
        const std::string& system,
        const std::vector<Message>& history,
        const std::string& user_prompt,
        const std::string& model,
        const std::vector<ToolDef>& tools,
        std::function<std::string(const std::string&, const std::string&)> executor,
        int max_iter = 8)
{
    json jtools = json::array();
    for (auto& td : tools) {
        json schema;
        try { schema = json::parse(td.params_schema); }
        catch (...) { schema = {{"type","object"},{"properties",json::object()}}; }
        jtools.push_back({
            {"name",td.name},{"description",td.description},{"input_schema",schema}
        });
    }

    json messages = json::array();
    for (auto& m : history) {
        std::string role = (m.role == "system") ? "user" : m.role;
        messages.push_back({{"role",role},{"content",m.content}});
    }
    if (!user_prompt.empty())
        messages.push_back({{"role","user"},{"content",user_prompt}});

    llm_log("claude_loop", "START model=" + model + " msgs=" + std::to_string(messages.size()) + " tools=" + std::to_string(jtools.size()));

    for (int iter = 0; iter < max_iter; ++iter) {
        bool force_final = (iter == max_iter - 1);
        json body;
        body["model"]      = model;
        body["max_tokens"] = 4096;
        body["messages"]   = messages;
        if (!system.empty()) body["system"] = system;
        // tools must always be sent: Anthropic rejects conversations containing
        // tool_use/tool_result blocks when the tools param is absent.
        body["tools"] = jtools;
        if (force_final) body["tool_choice"] = {{"type","none"}};

        std::string readBuffer;
        CURL* curl = make_curl();
        if (!curl) {
            llm_log("claude_loop_err", "iter=" + std::to_string(iter) + " curl init failed");
            return "{\"error\":\"curl init\"}";
        }

        std::string jsonStr = body.dump();
        llm_log("claude_loop", "iter=" + std::to_string(iter) + " body=" + std::to_string(jsonStr.size()) + "b msgs=" + std::to_string(messages.size()));

        struct curl_slist* hdrs = nullptr;
        hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
        std::string auth_hdr = "x-api-key: " + claude_api_key;
        hdrs = curl_slist_append(hdrs, auth_hdr.c_str());
        hdrs = curl_slist_append(hdrs, "anthropic-version: 2023-06-01");

        curl_easy_setopt(curl, CURLOPT_URL,           claude_baseUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS,    jsonStr.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER,    hdrs);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA,     &readBuffer);
        CURLcode rc = curl_easy_perform(curl);
        curl_slist_free_all(hdrs);
        curl_easy_cleanup(curl);

        if (rc != CURLE_OK) {
            if (g_cancel_requested.load()) {
                llm_log("claude_loop", "iter=" + std::to_string(iter) + " CANCELLED by user");
                return "{\"error\":\"cancelled\"}";
            }
            llm_log("claude_loop_err", "iter=" + std::to_string(iter) + " curl=" + curl_easy_strerror(rc));
            return "{\"error\":\"curl failed\"}";
        }

        llm_log("claude_loop", "iter=" + std::to_string(iter) + " resp=" + std::to_string(readBuffer.size()) + "b raw=" + log_sanitize(readBuffer));

        try {
            auto jRes = json::parse(readBuffer);
            if (jRes.contains("error")) {
                std::string err = jRes["error"].dump();
                llm_log("claude_loop_err", "iter=" + std::to_string(iter) + " API error: " + err);
                std::cerr << "[CLAUDE TOOL] " << err << "\n";
                return "{\"error\":\"api error\"}";
            }
            std::string stop_reason = jRes.value("stop_reason", "");
            llm_log("claude_loop", "iter=" + std::to_string(iter) + " stop_reason=" + stop_reason);
            auto& content = jRes["content"];

            if (stop_reason == "tool_use") {
                messages.push_back({{"role","assistant"},{"content",content}});
                json tool_results = json::array();
                for (auto& block : content) {
                    if (block.value("type","") != "tool_use") continue;
                    std::string tool_id = block.value("id","");
                    std::string fn_name = block.value("name","");
                    std::string fn_args = block.contains("input") ? block["input"].dump() : "{}";
                    llm_log("claude_tool_call", "iter=" + std::to_string(iter) + " fn=" + fn_name + " args=" + fn_args);
                    std::string result  = executor(fn_name, fn_args);
                    llm_log("claude_tool_result", "fn=" + fn_name + " result=" + result.substr(0, 500));
                    tool_results.push_back({
                        {"type","tool_result"},{"tool_use_id",tool_id},{"content",result}
                    });
                }
                messages.push_back({{"role","user"},{"content",tool_results}});
            } else {
                for (auto& block : content) {
                    if (block.value("type","") == "text") {
                        std::string resp = block.value("text","");
                        llm_log("claude_loop", "DONE iter=" + std::to_string(iter) + " resp_len=" + std::to_string(resp.size()) + " preview=" + resp.substr(0, 200));
                        return resp;
                    }
                }
                llm_log("claude_loop_err", "iter=" + std::to_string(iter) + " no text block, stop_reason=" + stop_reason);
                return "";
            }
        } catch (const std::exception& e) {
            llm_log("claude_loop_err", "iter=" + std::to_string(iter) + " parse: " + std::string(e.what()) + " raw=" + log_sanitize(readBuffer));
            std::cerr << "[CLAUDE TOOL PARSE] " << e.what() << "\n";
            return "{\"error\":\"parse failed\"}";
        }
    }
    llm_log("claude_loop_err", "max iterations reached (" + std::to_string(max_iter) + ")");
    return "{\"error\":\"max iterations\"}";
}
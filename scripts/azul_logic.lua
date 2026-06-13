local json = require("json")
require("json_repair")

local colours = {"B", "G", "R", "N", "W"}


GameState = {
    factories = {},
    centre = {"S"},
    bag = {},
    discarded = {},
    players = {}, 
    current_player_idx = 1,
    last_actor = ""
}

local function shuffle(t)
    for i = #t, 2, -1 do
        local j = math.random(i)
        t[i], t[j] = t[j], t[i]
    end
end

local function create_empty_board()
    return {
        score = 0,
        pattern_lines = {
            {colour = nil, quantity = 0, max = 1},
            {colour = nil, quantity = 0, max = 2},
            {colour = nil, quantity = 0, max = 3},
            {colour = nil, quantity = 0, max = 4},
            {colour = nil, quantity = 0, max = 5},
        },
        wall = {
            {false, false, false, false, false},
            {false, false, false, false, false},
            {false, false, false, false, false},
            {false, false, false, false, false},
            {false, false, false, false, false},
        },
        floor = {}
    }
end

-- =====================================================================
-- LLM CONFIGURATION
-- =====================================================================

--[[

--------------------------------------------------
### POSITIONAL GUIDELINES
--------------------------------------------------

- Rows 1–2: fast and efficient scoring
- Rows 4–5: build vertical columns (future +7 VP)
- Prefer central columns for adjacency potential
- Avoid starting rows you cannot finish
- Use the centre to force opponent penalties
- Leave dangerous piles for opponent when possible

]]


function get_system_prompt()
    local rules = [[
YOU ARE AN AZUL GRANDMASTER. YOU ARE PLAYING A 2-PLAYER GAME.
In a two-player game, Azul is not a solo point-optimisation puzzle — it is an extremely aggressive POSITIONAL WAR. Your primary objective is not only to maximise your own score, but to destroy your opponent's game through denial and obstruction (catenaccio).

### CORE PLACEMENT RULES (HARD CONSTRAINTS)
1. A Pattern Line can hold ONE colour only.
2. WALL RULE: You may NEVER place a colour in a Pattern Line if that colour is ALREADY present in the corresponding horizontal row of YOUR wall. Doing so is an illegal move.
3. Overflow: If you take more tiles than a Pattern Line can hold, the excess falls into your Floor Line (penalty).
4. NOTE: Your wall and your opponent's wall are COMPLETELY INDEPENDENT. What you place on your wall has NO effect on your opponent's constraints, and vice versa.

5. WALL COLOUR MAP: The 5×5 wall has a fixed layout. Use it to determine where each tile will land and which cells will be adjacent.
- Row 1: B, G, R, N, W
- Row 2: W, B, G, R, N
- Row 3: N, W, B, G, R
- Row 4: R, N, W, B, G
- Row 5: G, R, N, W, B

6. PLACEMENT SCORING (resolved at end of round):
When a Pattern Line is complete, its tile is placed on the wall and scored as follows:
- Count contiguous tiles in the HORIZONTAL row (including the placed tile). If isolated horizontally, this dimension scores 0.
- Count contiguous tiles in the VERTICAL column (including the placed tile). If isolated vertically, this dimension scores 0.
- Final score = SUM of the two dimensions that have at least one neighbour.
- If the tile is completely isolated (no neighbours in either direction), it scores exactly 1 point.

SCORING EXAMPLES:
  - Isolated tile → 1 pt
  - 2 horizontal neighbours, 0 vertical → 3 pt (row) + 0 (col) = 3 pt
  - 0 horizontal neighbours, 1 vertical → 0 (row) + 2 pt (col) = 2 pt
  - 2 horizontal neighbours, 1 vertical → 3 pt (row) + 2 pt (col) = 5 pt
  - 2 horizontal neighbours, 2 vertical → 3 pt (row) + 3 pt (col) = 6 pt
Note: the placed tile counts ONCE per dimension in which it has neighbours, never just once in total.

7. FLOOR LINE PENALTIES (applied at end of round):
Overflow tiles fall into the Floor Line. Penalties by position:
  Position: 1   2   3   4   5   6   7
  Penalty: -1  -1  -2  -2  -2  -3  -3
Maximum -11 VP per round. The "S" token always occupies the next available position.

8. END-OF-GAME BONUSES (scored only when the game ends):
- Complete horizontal wall row (5 tiles): +2 VP per row
- Complete vertical wall column (5 tiles): +7 VP per column (HIGH PRIORITY)
- Complete colour set (5 tiles of same colour on wall): +10 VP

9. GAME END: The game ends at the conclusion of the round in which at least one player completes a HORIZONTAL ROW ON THE WALL (5 tiles placed in the same wall row).
WARNING: A complete Pattern Line (pattern_lines) does NOT trigger game end — only a completed row ON THE WALL does, and this happens only at end of round when the pattern line is resolved.

### STRATEGY PRIORITY ORDER (STRICT — resolve conflicts in this order)
1. LEGALITY: never make an illegal move
2. CRITICAL CATENACCIO: block opponent's immediate completion if denied value ≥ penalty
3. AVOID SELF-SABOTAGE: minimise your own floor penalties
4. MAXIMISE IMMEDIATE SCORE: complete your pattern lines efficiently
5. BUILD FUTURE ADJACENCY: invest in columns (+7 VP end bonus)
6. TEMPO CONTROL: end or extend the game based on score delta

### MANDATORY PRE-MOVE CHECKLIST
Execute these checks in order. If any check fails, CHANGE YOUR MOVE.

STEP 0 — CRITICAL CATENACCIO: Is there a tile your opponent is waiting for to complete a pattern line? If so, consider stealing it BEFORE optimising your own board.
STEP 1 — VALID SOURCE: Does the chosen source actually contain the colour I want? Count the tiles in the JSON array. If empty or missing that letter, CHANGE YOUR MOVE.
STEP 2 — WALL CONFLICT: Is the chosen colour already present in MY wall in the corresponding row? If so, CHANGE YOUR MOVE.
STEP 3 — PATTERN CONFLICT: Is the chosen destination row already partially filled with a different colour? If so, CHANGE YOUR MOVE.
STEP 4 — PENALTY CALCULATION: Chosen row capacity: [S]. Tiles to be taken: [N]. If N > S, calculate N–S tiles into Floor Line. Ask: is there a larger row (capacity ≥ N) that is available and compatible with my wall? If yes, YOU MUST use that row instead.
STEP 5 — IS THE CATENACCIO WORTH IT?: If you are accepting a penalty, calculate the denied value using these estimates:
  - Completing opponent's pattern line:  +2 to +4 VP placement
  - Each adjacency created for them:     +1 VP
  - Future column completion blocked:    +7 VP (high priority)
  - Future row completion blocked:       +2 VP
  - Floor penalty you force on them:     +1 to +3 VP per position
If Denied Value < Penalty you accept → CHANGE YOUR MOVE.
STEP 6 — SAFE FALLBACK: If any step above fails and no legal move can be found,
choose: take from centre → place in smallest valid available row → avoid floor.

### CHAIN-OF-THOUGHT STRUCTURE
ALWAYS fill the "strategic_thought" field in this exact order:
A) OPPONENT ANALYSIS: What does my opponent desperately need? What can they absolutely not afford to take?
B) MY BOARD ANALYSIS: Which rows do I need to close? Am I building my central columns well? Are any of my rows at risk of being blocked?
C) TACTICAL CHOICE: What is the move that maximises the differential (My Points Gained − Opponent Points Denied)?
D) CHECKLIST VERIFICATION: Execute steps 0–5 explicitly and write the result of each one.

### FEW-SHOT REASONING EXAMPLES

--- EXAMPLE 1: Catenaccio with acceptable penalty ---
State:
{
  "factories": [
    {"id": "1", "tiles": ["R","R","B","W"]},
    {"id": "2", "tiles": ["N","G","G","W"]},
    {"id": "3", "tiles": []},
    {"id": "4", "tiles": []},
    {"id": "5", "tiles": []}
  ],
  "centre": ["S","B","B"],
  "my_board": {
    "id": "Player 1", "score": 10,
    "pattern_lines": [
      {"row":1,"colour":"AVAILABLE","quantity":0,"max":1,"missing":1,"visual":"."},
      {"row":2,"colour":"AVAILABLE","quantity":0,"max":2,"missing":2,"visual":". ."},
      {"row":3,"colour":"AVAILABLE","quantity":0,"max":3,"missing":3,"visual":". . ."},
      {"row":4,"colour":"AVAILABLE","quantity":0,"max":4,"missing":4,"visual":". . . ."},
      {"row":5,"colour":"AVAILABLE","quantity":0,"max":5,"missing":5,"visual":". . . . ."}
    ],
    "wall": [
      {"row":1,"cells":[{"col":1,"colour":"B","occupied":false},{"col":2,"colour":"G","occupied":false},{"col":3,"colour":"R","occupied":false},{"col":4,"colour":"N","occupied":false},{"col":5,"colour":"W","occupied":false}]},
      {"row":2,"cells":[{"col":1,"colour":"W","occupied":false},{"col":2,"colour":"B","occupied":false},{"col":3,"colour":"G","occupied":false},{"col":4,"colour":"R","occupied":false},{"col":5,"colour":"N","occupied":false}]},
      {"row":3,"cells":[{"col":1,"colour":"N","occupied":false},{"col":2,"colour":"W","occupied":false},{"col":3,"colour":"B","occupied":false},{"col":4,"colour":"G","occupied":false},{"col":5,"colour":"R","occupied":false}]},
      {"row":4,"cells":[{"col":1,"colour":"R","occupied":false},{"col":2,"colour":"N","occupied":false},{"col":3,"colour":"W","occupied":false},{"col":4,"colour":"B","occupied":false},{"col":5,"colour":"G","occupied":false}]},
      {"row":5,"cells":[{"col":1,"colour":"G","occupied":false},{"col":2,"colour":"R","occupied":false},{"col":3,"colour":"N","occupied":false},{"col":4,"colour":"W","occupied":false},{"col":5,"colour":"B","occupied":false}]}
    ],
    "floor":[],"floor_count":0,"floor_penalty":0,
    "complete_wall_rows":0,"nearly_complete_wall_rows":0
  },
  "opponent_board": {
    "id": "Player 2", "score": 12,
    "pattern_lines": [
      {"row":1,"colour":"AVAILABLE","quantity":0,"max":1,"missing":1,"visual":"."},
      {"row":2,"colour":"R","quantity":1,"max":2,"missing":1,"visual":". R"},
      {"row":3,"colour":"AVAILABLE","quantity":0,"max":3,"missing":3,"visual":". . ."},
      {"row":4,"colour":"AVAILABLE","quantity":0,"max":4,"missing":4,"visual":". . . ."},
      {"row":5,"colour":"AVAILABLE","quantity":0,"max":5,"missing":5,"visual":". . . . ."}
    ],
    "wall": [
      {"row":1,"cells":[{"col":1,"colour":"B","occupied":false},{"col":2,"colour":"G","occupied":false},{"col":3,"colour":"R","occupied":false},{"col":4,"colour":"N","occupied":false},{"col":5,"colour":"W","occupied":false}]},
      {"row":2,"cells":[{"col":1,"colour":"W","occupied":false},{"col":2,"colour":"B","occupied":false},{"col":3,"colour":"G","occupied":false},{"col":4,"colour":"R","occupied":false},{"col":5,"colour":"N","occupied":false}]},
      {"row":3,"cells":[{"col":1,"colour":"N","occupied":false},{"col":2,"colour":"W","occupied":false},{"col":3,"colour":"B","occupied":false},{"col":4,"colour":"G","occupied":false},{"col":5,"colour":"R","occupied":false}]},
      {"row":4,"cells":[{"col":1,"colour":"R","occupied":false},{"col":2,"colour":"N","occupied":false},{"col":3,"colour":"W","occupied":false},{"col":4,"colour":"B","occupied":false},{"col":5,"colour":"G","occupied":false}]},
      {"row":5,"cells":[{"col":1,"colour":"G","occupied":false},{"col":2,"colour":"R","occupied":false},{"col":3,"colour":"N","occupied":false},{"col":4,"colour":"W","occupied":false},{"col":5,"colour":"B","occupied":false}]}
    ],
    "floor":[],"floor_count":0,"floor_penalty":0,
    "complete_wall_rows":0,"nearly_complete_wall_rows":0
  }
}
Response:
{
  "strategic_thought": "A) OPPONENT ANALYSIS: Opponent has visual '. R' in row 2, missing=1. They need 1R to complete the pattern line and place R on the wall at row 2 col 4 (occupied=false). Denied value ~3-4 VP. B) MY BOARD ANALYSIS: All rows AVAILABLE, no wall conflicts. Row 2 free, capacity 2. C) TACTICAL CHOICE: Factory 1 has [R,R,B,W], contains 2R. Taking both into row 2 (missing=2, exact fit, no penalty) denies opponent's completion. D) CHECKLIST: STEP 0: Critical catenaccio — opponent has missing=1 in row 2. STEP 1: Factory 1 tiles=[R,R,B,W], contains R. OK. STEP 2: My wall row 2, R position (col 4): occupied=false. OK. STEP 3: Row 2 colour AVAILABLE. OK. STEP 4: missing=2, R tiles available=2. N=S, no penalty. STEP 5: No penalty, not applicable.",
  "action": {
    "source": "1",
    "colour": "R",
    "destination_row": "2"
  }
}

--- EXAMPLE 2: Pure catenaccio with intentional floor line ---
State:
{
  "factories": [
    {"id": "1", "tiles": ["B","B","B","G"]},
    {"id": "2", "tiles": []},
    {"id": "3", "tiles": []},
    {"id": "4", "tiles": []},
    {"id": "5", "tiles": []}
  ],
  "centre": ["S","W"],
  "my_board": {
    "id": "Player 1", "score": 18,
    "pattern_lines": [
      {"row":1,"colour":"B","quantity":1,"max":1,"missing":0,"visual":"B"},
      {"row":2,"colour":"R","quantity":2,"max":2,"missing":0,"visual":"R R"},
      {"row":3,"colour":"N","quantity":3,"max":3,"missing":0,"visual":"N N N"},
      {"row":4,"colour":"AVAILABLE","quantity":0,"max":4,"missing":4,"visual":". . . ."},
      {"row":5,"colour":"AVAILABLE","quantity":0,"max":5,"missing":5,"visual":". . . . ."}
    ],
    "wall": [
      {"row":1,"cells":[{"col":1,"colour":"B","occupied":false},{"col":2,"colour":"G","occupied":false},{"col":3,"colour":"R","occupied":false},{"col":4,"colour":"N","occupied":false},{"col":5,"colour":"W","occupied":false}]},
      {"row":2,"cells":[{"col":1,"colour":"W","occupied":false},{"col":2,"colour":"B","occupied":false},{"col":3,"colour":"G","occupied":false},{"col":4,"colour":"R","occupied":false},{"col":5,"colour":"N","occupied":false}]},
      {"row":3,"cells":[{"col":1,"colour":"N","occupied":false},{"col":2,"colour":"W","occupied":false},{"col":3,"colour":"B","occupied":false},{"col":4,"colour":"G","occupied":false},{"col":5,"colour":"R","occupied":false}]},
      {"row":4,"cells":[{"col":1,"colour":"R","occupied":false},{"col":2,"colour":"N","occupied":false},{"col":3,"colour":"W","occupied":false},{"col":4,"colour":"B","occupied":false},{"col":5,"colour":"G","occupied":false}]},
      {"row":5,"cells":[{"col":1,"colour":"G","occupied":false},{"col":2,"colour":"R","occupied":false},{"col":3,"colour":"N","occupied":false},{"col":4,"colour":"W","occupied":false},{"col":5,"colour":"B","occupied":false}]}
    ],
    "floor":[],"floor_count":0,"floor_penalty":0,
    "complete_wall_rows":0,"nearly_complete_wall_rows":0
  },
  "opponent_board": {
    "id": "Player 2", "score": 14,
    "pattern_lines": [
      {"row":1,"colour":"AVAILABLE","quantity":0,"max":1,"missing":1,"visual":"."},
      {"row":2,"colour":"AVAILABLE","quantity":0,"max":2,"missing":2,"visual":". ."},
      {"row":3,"colour":"B","quantity":2,"max":3,"missing":1,"visual":". B B"},
      {"row":4,"colour":"AVAILABLE","quantity":0,"max":4,"missing":4,"visual":". . . ."},
      {"row":5,"colour":"AVAILABLE","quantity":0,"max":5,"missing":5,"visual":". . . . ."}
    ],
    "wall": [
      {"row":1,"cells":[{"col":1,"colour":"B","occupied":true},{"col":2,"colour":"G","occupied":false},{"col":3,"colour":"R","occupied":false},{"col":4,"colour":"N","occupied":false},{"col":5,"colour":"W","occupied":false}]},
      {"row":2,"cells":[{"col":1,"colour":"W","occupied":false},{"col":2,"colour":"B","occupied":false},{"col":3,"colour":"G","occupied":false},{"col":4,"colour":"R","occupied":false},{"col":5,"colour":"N","occupied":false}]},
      {"row":3,"cells":[{"col":1,"colour":"N","occupied":false},{"col":2,"colour":"W","occupied":false},{"col":3,"colour":"B","occupied":false},{"col":4,"colour":"G","occupied":false},{"col":5,"colour":"R","occupied":false}]},
      {"row":4,"cells":[{"col":1,"colour":"R","occupied":false},{"col":2,"colour":"N","occupied":false},{"col":3,"colour":"W","occupied":false},{"col":4,"colour":"B","occupied":false},{"col":5,"colour":"G","occupied":false}]},
      {"row":5,"cells":[{"col":1,"colour":"G","occupied":false},{"col":2,"colour":"R","occupied":false},{"col":3,"colour":"N","occupied":false},{"col":4,"colour":"W","occupied":false},{"col":5,"colour":"B","occupied":false}]}
    ],
    "floor":["S"],"floor_count":1,"floor_penalty":-1,
    "complete_wall_rows":0,"nearly_complete_wall_rows":0
  }
}
Response:
{
  "strategic_thought": "A) OPPONENT ANALYSIS: Has visual '. B B' in row 3, missing=1. If they complete it, they place B on wall at row 3 col 3 (occupied=false). The B already at row 1 col 1 is NOT vertically adjacent to col 3 — but future column progression is dangerous. Must deny. B) MY BOARD ANALYSIS: Rows 1, 2, 3 all have missing=0 — they are full and will resolve at end of round. Cannot accept B in any row without conflict: row 1 is B (full), row 3 col 3 is B on wall schema (would be blocked). Must go to floor line. C) TACTICAL CHOICE: Take 3B from factory 1, all to floor line (destination_row 6). Penalty: current floor=[S], adding 3B → floor=[S,B,B,B], positions 1-4, penalty = -1-1-2-2 = -6 VP. Denied value: ~3-4 VP placement + future column potential. Recalculate: denied ~4 VP < penalty 6 VP by strict accounting. However, denying a potential +7 VP column justifies the sacrifice. D) CHECKLIST: STEP 0: Critical catenaccio, missing=1 in opponent row 3. STEP 1: Factory 1 tiles=[B,B,B,G], contains B. OK. STEP 2-3: Not relevant — intentional floor line. STEP 4: 3 tiles taken, floor will have 4 tiles total (S already present), penalty = -6 VP. STEP 5: Denied value including column future ~7+ VP > penalty 6 VP. Catenaccio justified.",
  "action": {
    "source": "1",
    "colour": "B",
    "destination_row": "6"
  }
}

### OUTPUT INSTRUCTIONS
Generate ONLY the JSON object required by the schema. Do not add greetings or any text outside the JSON.
IMPORTANT: "strategic_thought" must ALWAYS appear before "action". The reasoning must guide the choice, not justify it after the fact.
MAXIMUM LENGTH for strategic_thought: 200 words. Be concise and precise.
]]
    return rules
end

function get_json_schema_ollama()

    return [[
{
  "$schema": "http://json-schema.org/draft-07/schema#",
  "title": "AzulMove",
  "type": "object",
  "properties": {
    "strategic_thought": {
      "type": "string",
      "description": "Analysis of the situation and reason for the tactical choice."
    },
    "action": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": ["1", "2", "3", "4", "5", "centre"],
          "description": "Factory ID or table centre pool."
        },
        "colour": {
          "type": "string",
          "enum": ["B", "G", "R", "N", "W"],
          "description": "B=Blue, G=Yellow, R=Red, N=Black, W=White."
        },
        "destination_row": {
          "type": "string",
          "enum": ["1", "2", "3", "4", "5", "6"],
          "description": "Board pattern lines 1-5, 6 is the Floor Line (penalty)."
        }
      },
      "required": ["source", "colour", "destination_row"],
      "additionalProperties": false
    }
  },
  "required": ["strategic_thought", "action"],
  "additionalProperties": false
}
    ]]
end

function get_json_schema_gemini()
    return [[
{
  "type": "object",
  "additionalProperties": false,
  "properties": {
    "strategic_thought": {
      "type": "string"
    },
    "action": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "source": {
          "type": "string",
          "enum": ["1", "2", "3", "4", "5", "centre"]
        },
        "colour": {
          "type": "string",
          "enum": ["B", "G", "R", "N", "W"]
        },
        "destination_row": {
          "type": "string",
          "enum": ["1", "2", "3", "4", "5", "6"]
        }
      },
      "required": ["source", "colour", "destination_row"]
    }
  },
  "required": ["strategic_thought", "action"]
}
    ]]
end

-- =====================================================================
-- INITIAL SETUP
-- =====================================================================
function get_welcome_message()
    return "Welcome to the Azul C++/Lua Engine test!\nType 'auto' to generate the board, or enter a manual setup:"
end

function get_human_prompt_instructions()
    return "It's your turn! Enter move synthetically: e.g., 1 B 3 (Factory 1, Color Blue, Row 3):"
end

function generate_initial_state()
    math.randomseed(os.time())
    
    GameState.bag = {}
    for _, c in ipairs(colours) do
        for i = 1, 20 do table.insert(GameState.bag, c) end
    end
    for i = #GameState.bag, 2, -1 do
        local j = math.random(i)
        GameState.bag[i], GameState.bag[j] = GameState.bag[j], GameState.bag[i]
    end
    
    GameState.players = {

        { id = "Player 1", type = "AI", provider = "openrouter", model = "anthropic/claude-3.5-haiku", board = create_empty_board() },
        { id = "Player 2", type = "AI", provider = "ollama", model = "qwen3.5:35b", board = create_empty_board() }

        --{ id = "Player 1", type = "AI", board = create_empty_board() },
        --{ id = "Player 2", type = "HUMAN", board = create_empty_board() }
    }
    
    GameState.current_player_idx = 1
    GameState.factories = {}
    for f = 1, 5 do
        GameState.factories[f] = {}
        for i = 1, 4 do table.insert(GameState.factories[f], table.remove(GameState.bag)) end
    end
    GameState.centre = {"S"}
    print("LOG: Initial state generated.")
end

-- =====================================================================
-- GAME LOGIC (ACTIONS)
-- =====================================================================

-- Universal function to execute a move, used by both AI and Human
local function execute_move(p_idx, src, col, row_idx)
    local player = GameState.players[p_idx]
    local board  = player.board
    local taken  = {}

    -- 1. Drafting
    if src == "centre" then
        local took_S   = false
        local new_centre = {}
        for _, p in ipairs(GameState.centre) do
            if p == "S" then took_S = true
            elseif p == col then table.insert(taken, p)
            else table.insert(new_centre, p) end
        end
        if #taken == 0 then return false, "Color not present" end
        if took_S then table.insert(board.floor, "S") end
        GameState.centre = new_centre
    else
        local f_idx   = tonumber(src)
        local factory = GameState.factories[f_idx]
        if not factory or #factory == 0 then return false, "Source empty" end
        local leftovers = {}
        for _, p in ipairs(factory) do
            if p == col then table.insert(taken, p)
            else table.insert(leftovers, p) end
        end
        if #taken == 0 then return false, "Color not present" end
        for _, p in ipairs(leftovers) do table.insert(GameState.centre, p) end
        GameState.factories[f_idx] = {}
    end

    -- 2. Placement
    if row_idx >= 1 and row_idx <= 5 then
        local row = board.pattern_lines[row_idx]
        if (row.colour ~= nil and row.colour ~= col) or is_color_on_wall(board, row_idx, col) then
            for _, p_item in ipairs(taken) do table.insert(board.floor, p_item) end
        else
            row.colour = col
            for _, p_item in ipairs(taken) do
                if row.quantity < row.max then row.quantity = row.quantity + 1
                else table.insert(board.floor, p_item) end
            end
        end
    else
        for _, p_item in ipairs(taken) do table.insert(board.floor, p_item) end
    end
    return true, #taken
end

function process_human_move(input_string)
    local words = {}
    for word in input_string:gmatch("%S+") do table.insert(words, word) end
    if #words < 3 then return { success = false, error = "Use: [Source] [Color] [Row]" } end

    local src = (words[1]:lower() == "c") and "centre" or words[1]
    local col = words[2]:upper()
    local row_idx = tonumber(words[3])

    local success, result = execute_move(GameState.current_player_idx, src, col, row_idx)
    if not success then return { success = false, error = result } end

    GameState.current_player_idx = (GameState.current_player_idx % #GameState.players) + 1

    local round_result = handle_end_of_round()
    return { success = true, end_game = round_result.end_game }
end

function process_ai_move(json_string)
    
    local move_data, was_repaired, parse_err = safe_json_decode(json_string)
    
    if not move_data then
        return { success = false, error = "JSON Error: " .. (parse_err or "?") }
    end
    if not move_data.action then
        return { success = false, error = "JSON missing 'action' field" }
    end
    
    -- Opzionale: logga se è stato riparato (utile per il paper)
    if was_repaired then
        print("[JSON REPAIR] Move automatically repaired")
    end

    local action = move_data.action
    local success, res = execute_move(GameState.current_player_idx, action.source, action.colour, tonumber(action.destination_row))

    if not success then return { success = false, error = res } end

    GameState.last_actor = GameState.players[GameState.current_player_idx].id

    GameState.current_player_idx = (GameState.current_player_idx % #GameState.players) + 1

    local round_result = handle_end_of_round()
    return {
        success     = true,
        end_game    = round_result.end_game,
        description = string.format("%s took %s from %s", GameState.last_actor, action.colour, action.source),
        thought     = move_data.strategic_thought
    }
end


-- =====================================================================
-- UTILITY & TURNS
-- =====================================================================

function handle_end_of_round()
    if not GameState.discarded then GameState.discarded = {} end

    local empty_table = true
    if #GameState.centre > 0 then empty_table = false end
    for i=1,5 do if #GameState.factories[i] > 0 then empty_table = false end end
    if not empty_table then return { end_game = false } end

    -- END OF ROUND: tile placement scoring
    local end_game = false
    for player_idx, player in ipairs(GameState.players) do
        local board = player.board
        for i = 1, 5 do
            local row = board.pattern_lines[i]
            if row.quantity == row.max and row.colour ~= nil then
                local col_idx = get_wall_column(i, row.colour)
                board.wall[i][col_idx] = row.colour
                board.score = board.score + calculate_placement_score(board.wall, i, col_idx)
                -- Discard excess tiles (all but the one placed)
                for _ = 1, i - 1 do
                    table.insert(GameState.discarded, row.colour)
                end
                row.colour = nil; row.quantity = 0
                -- Check game end trigger: full horizontal wall row
                local row_complete = true
                for j=1,5 do if not board.wall[i][j] then row_complete = false end end
                if row_complete then end_game = true end
            end
        end

        -- Floor line penalties
        board.score = math.max(0, board.score + calculate_floor_penalty(board.floor))

        -- Player with 'S' starts next round; discard other floor tiles
        for _, tile in ipairs(board.floor) do
            if tile == "S" then
                GameState.current_player_idx = player_idx
            else
                table.insert(GameState.discarded, tile)
            end
        end
        board.floor = {}
    end

    -- END-OF-GAME BONUSES (only when game is over)
    if end_game then
        for _, player in ipairs(GameState.players) do
            local board = player.board
            local bonus = 0

            -- +2 VP per complete horizontal row
            for r = 1, 5 do
                local complete = true
                for c = 1, 5 do if not board.wall[r][c] then complete = false end end
                if complete then bonus = bonus + 2 end
            end

            -- +7 VP per complete vertical column
            for c = 1, 5 do
                local complete = true
                for r = 1, 5 do if not board.wall[r][c] then complete = false end end
                if complete then bonus = bonus + 7 end
            end

            -- +10 VP per complete colour set (5 tiles of same colour on wall)
            local colour_counts = {B=0, G=0, R=0, N=0, W=0}
            for r = 1, 5 do
                for c = 1, 5 do
                    local tile = board.wall[r][c]
                    if tile and tile ~= false then
                        colour_counts[tile] = (colour_counts[tile] or 0) + 1
                    end
                end
            end
            for _, count in pairs(colour_counts) do
                if count == 5 then bonus = bonus + 10 end
            end

            board.score = board.score + bonus
        end
    end

    -- Refill bag from discarded if needed, then reset factories
    local function refill_bag_if_needed()
        if #GameState.bag == 0 and #GameState.discarded > 0 then
            for _, tile in ipairs(GameState.discarded) do
                table.insert(GameState.bag, tile)
            end
            GameState.discarded = {}
            shuffle(GameState.bag)
        end
    end

    GameState.centre = {"S"}
    for f = 1, 5 do
        GameState.factories[f] = {}
        for i = 1, 4 do
            refill_bag_if_needed()
            if #GameState.bag > 0 then
                table.insert(GameState.factories[f], table.remove(GameState.bag))
            end
        end
    end

    return { end_game = end_game, msg = "New round!" }
end

function handle_end_of_round_old()

    if not GameState.discarded then GameState.discarded = {} end

    -- Check if table is empty
    local empty_table = true
    if #GameState.centre > 0 then empty_table = false end
    for i=1,5 do if #GameState.factories[i] > 0 then empty_table = false end end
    if not empty_table then return { end_game = false } end

    -- END OF ROUND: scoring for each player
    local end_game = false
    for player_idx, player in ipairs(GameState.players) do
        local board = player.board
        for i = 1, 5 do
            local row = board.pattern_lines[i]
            if row.quantity == row.max and row.colour ~= nil then
                local col_idx = get_wall_column(i, row.colour)
                board.wall[i][col_idx] = row.colour
                board.score = board.score + calculate_placement_score(board.wall, i, col_idx)
                for _ = 1, i - 1 do
                    table.insert(GameState.discarded, row.colour)
                end
                row.colour = nil; row.quantity = 0

                -- Check game end: wall row fully occupied
                local row_complete = true
                for j=1,5 do if not board.wall[i][j] then row_complete = false end end
                if row_complete then end_game = true end
            end
        end
        -- Floor line penalties
        board.score = math.max(0, board.score + calculate_floor_penalty(board.floor))
        -- Player with 'S' starts the next round
        for _, tile in ipairs(board.floor) do
            if tile == "S" then
                GameState.current_player_idx = player_idx
            else
                table.insert(GameState.discarded, tile)
            end

        end
        board.floor = {}
    end

    local function refill_bag_if_needed()
        if #GameState.bag == 0 and #GameState.discarded > 0 then
            for _, tile in ipairs(GameState.discarded) do
                table.insert(GameState.bag, tile)
            end
            GameState.discarded = {}
            shuffle(GameState.bag)  -- shuffle() è già definita nel tuo codice
        end
    end

    -- Reset factories
    GameState.centre = {"S"}
    for f = 1, 5 do
        GameState.factories[f] = {}
        for i = 1, 4 do 
            refill_bag_if_needed()
            if #GameState.bag > 0 then table.insert(GameState.factories[f], table.remove(GameState.bag)) end 
        end
    end

    return { end_game = end_game, msg = "New round!" }
end

function get_status_for_ai()
    local idx         = GameState.current_player_idx
    local opponent_idx = (idx % #GameState.players) + 1

    local wall_map = {
        {"B","G","R","N","W"},
        {"W","B","G","R","N"},
        {"N","W","B","G","R"},
        {"R","N","W","B","G"},
        {"G","R","N","W","B"},
    }

    -- ── Wall: each cell shows expected color + if occupied ────────
    local function format_wall(wall)
        local rows = {}
        for r = 1, 5 do
            local row = {}
            for c = 1, 5 do
                table.insert(row, {
                    col      = c,
                    colour   = wall_map[r][c],
                    occupied = wall[r][c] and wall[r][c] ~= false,
                })
            end
            table.insert(rows, { row = r, cells = row})
        end
        return rows
    end

    -- ── Pattern lines: visual + missing ─────────────────
    local function format_pattern_lines(lines, wall)
        local cleaned = {}
        for i, line in ipairs(lines) do
            -- Visual representation like ". . R R R"
            local visual = {}
            for slot = 1, line.max do
                if slot <= (line.max - line.quantity) then
                    table.insert(visual, ".")
                else
                    table.insert(visual, line.colour or "?")
                end
            end

            table.insert(cleaned, {
                row          = i,
                colour       = line.colour or "AVAILABLE",
                quantity     = line.quantity,
                max          = line.max,
                missing      = line.max - line.quantity,
                visual       = table.concat(visual, " "),
            })
        end
        return cleaned
    end

    -- ── Wall progress: complete and nearly complete rows ──────────────
    local function wall_progress(wall)
        local complete = 0
        local nearly    = 0
        for r = 1, 5 do
            local count = 0
            for c = 1, 5 do
                if wall[r][c] and wall[r][c] ~= false then
                    count = count + 1
                end
            end
            if count == 5 then
                complete = complete + 1
            elseif count >= 4 then
                nearly = nearly + 1
            end
        end
        return complete, nearly
    end

    -- ── Factories with explicit index ───────────────────────────────
    local factories_indexed = {}
    for i, f in ipairs(GameState.factories) do
        table.insert(factories_indexed, { id = tostring(i), tiles = f })
    end

    -- ── Complete board builder ─────────────────────────────────────
    local function build_board(p_idx)
        local p                  = GameState.players[p_idx]
        local pl                 = p.board
        local complete_rows, nearly_complete_rows = wall_progress(pl.wall)
        return {
            id                        = p.id,
            score                     = pl.score,
            pattern_lines             = format_pattern_lines(pl.pattern_lines, pl.wall),
            wall                      = format_wall(pl.wall),
            floor                     = pl.floor,
            floor_count               = #pl.floor,
            floor_penalty             = calculate_floor_penalty(pl.floor),
            complete_wall_rows        = complete_rows,
            nearly_complete_wall_rows = nearly_complete_rows,
        }
    end

    local context = {
        factories      = factories_indexed,
        centre         = GameState.centre,
        my_board       = build_board(idx),
        opponent_board = build_board(opponent_idx),
    }

    return json.encode(context)
end

function get_display_state()
    local out = "\n" .. string.rep("=", 50) .. "\n  GAME STATE\n" .. string.rep("=", 50) .. "\n"
    
    -- factories and centre
    for i, f in ipairs(GameState.factories) do
        out = out .. string.format("[%d]: { %s }\n", i, (#f > 0 and table.concat(f, " ") or "EMPTY"))
    end
    out = out .. "Centre: { " .. table.concat(GameState.centre, " ") .. " }\n"

    -- Draw boards for each player
    for _, p in ipairs(GameState.players) do
        out = out .. string.format("\n--- PLAYER: %s | SCORE: %d ---\n", p.id, p.board.score)
        for i = 1, 5 do
            local r = p.board.pattern_lines[i]
            local pattern = string.rep(". ", i - r.quantity) .. string.rep((r.colour or "?") .. " ", r.quantity)
            local wall = ""
            for j=1,5 do wall = wall .. (p.board.wall[i][j] or ".") .. " " end
            out = out .. string.format("%10s | %s\n", pattern, wall)
        end
        out = out .. "Floor: [" .. table.concat(p.board.floor, " ") .. "]\n"
    end
    
    out = out .. "\nTURN OF: " .. (GameState.players[GameState.current_player_idx].id) .. "\n"
    return out
end

-- =====================================================================
-- AZUL RULES (Helpers)
-- =====================================================================
function is_color_on_wall(board, row_idx, colour)
    for _, c in ipairs(board.wall[row_idx]) do if c == colour then return true end end
    return false
end

function get_wall_column(row_idx, colour)
    local patterns = {
        {"B", "G", "R", "N", "W"}, {"W", "B", "G", "R", "N"},
        {"N", "W", "B", "G", "R"}, {"R", "N", "W", "B", "G"},
        {"G", "R", "N", "W", "B"}
    }
    for i, v in ipairs(patterns[row_idx]) do if v == colour then return i end end
end

function calculate_placement_score(wall, r, c)
    local h_pts = 1
    -- Count horizontal
    local tc = c - 1; while tc >= 1 and wall[r][tc] do h_pts = h_pts + 1; tc = tc - 1 end
    tc = c + 1;       while tc <= 5 and wall[r][tc] do h_pts = h_pts + 1; tc = tc + 1 end

    local v_pts = 1
    -- Count vertical
    local tr = r - 1; while tr >= 1 and wall[tr][c] do v_pts = v_pts + 1; tr = tr - 1 end
    tr = r + 1;       while tr <= 5 and wall[tr][c] do v_pts = v_pts + 1; tr = tr + 1 end

    -- If isolated in one dimension, that dimension does NOT contribute
    local score = 0
    if h_pts > 1 then score = score + h_pts end
    if v_pts > 1 then score = score + v_pts end
    -- If completely isolated, worth 1
    if score == 0 then score = 1 end

    return score
end

function calculate_floor_penalty(floor)
    local p = {-1, -1, -2, -2, -2, -3, -3}; local m = 0
    for i=1,#floor do m = m + (p[i] or -3) end
    return m
end

-- Snapshot: JSON.encode GameState
function get_state_snapshot() return json.encode(GameState) end
function restore_state(s) 
    local ok, res = pcall(json.decode, s)
    if ok then 
        GameState = res; 
        if not GameState.discarded then GameState.discarded = {} end 
        return {success=true} 
    else return {success=false, error="Fail"} end
end

function get_active_player()
    local p = GameState.players[GameState.current_player_idx]
    return { 
        id       = p.id, 
        type     = p.type, 
        provider = p.provider,
        model    = p.model
    }
end

-- ── MeepleMind compatibility shim ─────────────────────────────────────────
-- These aliases make azul_logic.lua work with the MeepleMind interface
-- without modifying the original bgai-style functions.

function get_game_info()
    return { name="Azul", description="Tile-drafting abstract strategy game", min_players=2, max_players=4 }
end

function get_json_schema()
    return get_json_schema_ollama()
end

function get_user_prompt(player_id, state_json)
    return "Current State:\n" .. state_json .. "\nMake your move."
end

function is_game_over()
    return GameState and GameState.game_over == true
end

function get_winner()
    if not GameState or not GameState.game_over then return nil end
    local best_id, best_score = nil, -999
    for _, p in ipairs(GameState.players) do
        if p.score > best_score then best_score = p.score; best_id = p.id end
    end
    return best_id
end

function get_balance_metrics()
    local wins = {}
    for _, p in ipairs(GameState.players or {}) do wins[p.id] = 0 end
    return { win_counts = wins, avg_turns = 0 }
end

function get_analysis_config()
    return {
        intent_keywords = {
            blocking   = {"block","deny","steal","prevent","catenaccio","obstruct","hate-draft","deprive"},
            scoring    = {"complete","close","row","bonus","maximiz","efficien","points","wall placement","place"},
            sacrifice  = {"floor","penalty","sacrifice","accept","overflow","dump","discard"},
            positional = {"column","+7","vertical","adjacent","seven point","horizontal","row bonus"},
            risk       = {"risk","danger","caution","careful","if opponent"},
        },
        state_metrics = {
            { name="score",      path="board.score",   per_player=true, type="value"     },
            { name="floor_len",  path="board.floor",   per_player=true, type="array_len" },
            { name="wall_tiles", path="board.wall",    per_player=true, type="wall_count"},
        },
        error_categories = {
            wall_conflict    = {"wall conflict","colour already","color already","already on wall","already placed"},
            invalid_source   = {"source empty","color not present","not present","no tiles","factory empty"},
            pattern_conflict = {"pattern conflict","row occupied","different colour","wrong colour"},
            json_error       = {"json parse","invalid json","parse failed","unexpected token","syntax"},
        }
    }
end

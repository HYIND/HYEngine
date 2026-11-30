-- Tetris.lua
-- 俄罗斯方块控制脚本：挂在场景中的控制实体 TetrisController 上。
--
-- 控制实体需要的组件：
--   * Script（本脚本）
--   * PlayerInput      —— 由 require_components 自动补齐
--   * TagCurrentControl —— 需在场景/编辑器中添加，否则收不到按键
--
-- 依赖的引擎模块：
--   * GamePlayModule 的 TetrisModule（Tetris.set_ui_text / Tetris.set_ui_visible /
--     Tetris.clear_row_fx / Tetris.play_sfx）—— 计分板 UI、整行消除特效与消除音效；
--     缺失时游戏逻辑照常，只是没有 HUD、特效和音效
--
-- 按键（KeyMapManager 默认映射）：
--   A / D   左右移动（按住自动连发）
--   W       顺时针旋转        Z  逆时针旋转
--   S       软降（加速下落）  Space 硬降（直接落底）
--   R       游戏结束后重新开始
--
-- UI：场景中的 UI 实体（engine.uiview，viewName = "GameUI"）指向 gaming_local.ui，
--     里面有 ScorePanel（ScoreValue/LinesValue/LevelValue）和 GameOverPanel。
--     分数只在变化时同步，文档加载晚于脚本时会自动重试。
--
--
-- 坐标约定与 Tetris.scene 一致：格子 1x1x1，第 col 列、第 row 行（均从 0 开始，row 0 在最下）
-- 的格子中心在 (col - 4.5, row + 0.5, 0)。预览区中心在 (9.5, 16)。

require_components = { 
    "PlayerInput"
}

-- ============================================================ 配置
local COLS, ROWS       = 10, 20
local SPAWN_ROW        = ROWS - 1        -- 新方块出生时最高格所在行
local PREVIEW_CENTER   = { x = 9.5, y = 16.0 }

local DAS_DELAY        = 0.17            -- 按住左右后开始连发的延迟（秒）
local DAS_REPEAT       = 0.05            -- 连发间隔（秒）
local SOFT_DROP_STEP   = 0.08             -- 软降时每格间隔（秒）
local LOCK_DELAY       = 0.5             -- 落地后到锁定的缓冲时间（秒）
local LINE_SCORE       = { 100, 300, 500, 800 }
local LINES_PER_LEVEL  = 10

-- 音效表：key -> 音频资产（值填资产路径或 GUID 都行，如 "Assets/Audio/clear.wav" 或 guid）。
-- 换音效/加音效只改这张表；值留空（"" 或 nil）表示静默跳过，不报错。
-- BGM 不在这里配：BGM 走场景里的 BGM 实体（engine.audioSource 组件，autoplay + loop）。
local SFX = {
    clear1 = "Assets/Audio/Au_1_Default_Attacked.wav.meta",        -- 消除 1 行
    clear2 = "",        -- 消除 2 行
    clear3 = "",        -- 消除 3 行
    clear4 = "",        -- 消除 4 行（四连消，建议用更炸的一条）
}

-- 消除音效回退：clearN 未配置（nil 或空串）时逐级向下找（clear4 → clear3 → … → clear1），
-- 全都未配置返回 nil（调用方静默跳过）
local function resolve_clear_sfx(n)
    while n >= 1 do
        local guid = SFX["clear" .. n]
        if guid and guid ~= "" then
            return guid
        end
        n = n - 1
    end
    return nil
end

local COLORS = {
    I = vec3.new(0.0, 0.9, 0.9),
    O = vec3.new(0.95, 0.85, 0.0),
    T = vec3.new(0.7, 0.2, 0.9),
    S = vec3.new(0.1, 0.85, 0.2),
    Z = vec3.new(0.9, 0.15, 0.15),
    J = vec3.new(0.15, 0.35, 0.95),
    L = vec3.new(0.95, 0.55, 0.1),
}

-- 每种方块的 4 个旋转状态，每个状态 4 个格子偏移 {dx, dy}（dy 向上为正）
local SHAPES = {
    I = { {{-1,0},{0,0},{1,0},{2,0}},  {{1,1},{1,0},{1,-1},{1,-2}},
          {{-1,-1},{0,-1},{1,-1},{2,-1}}, {{0,1},{0,0},{0,-1},{0,-2}} },
    O = { {{0,0},{1,0},{0,-1},{1,-1}}, {{0,0},{1,0},{0,-1},{1,-1}},
          {{0,0},{1,0},{0,-1},{1,-1}}, {{0,0},{1,0},{0,-1},{1,-1}} },
    T = { {{-1,0},{0,0},{1,0},{0,1}},  {{0,1},{0,0},{0,-1},{1,0}},
          {{-1,0},{0,0},{1,0},{0,-1}}, {{0,1},{0,0},{0,-1},{-1,0}} },
    S = { {{-1,0},{0,0},{0,1},{1,1}},  {{0,1},{0,0},{1,0},{1,-1}},
          {{-1,-1},{0,-1},{0,0},{1,0}}, {{-1,1},{-1,0},{0,0},{0,-1}} },
    Z = { {{-1,1},{0,1},{0,0},{1,0}},  {{1,1},{1,0},{0,0},{0,-1}},
          {{-1,0},{0,0},{0,-1},{1,-1}}, {{0,1},{0,0},{-1,0},{-1,-1}} },
    J = { {{-1,1},{-1,0},{0,0},{1,0}}, {{0,1},{1,1},{0,0},{0,-1}},
          {{-1,0},{0,0},{1,0},{1,-1}}, {{0,1},{0,0},{0,-1},{-1,-1}} },
    L = { {{1,1},{-1,0},{0,0},{1,0}},  {{0,1},{0,0},{0,-1},{1,-1}},
          {{-1,0},{0,0},{1,0},{-1,-1}}, {{-1,1},{0,1},{0,0},{0,-1}} },
}
local PIECE_NAMES = { "I", "O", "T", "S", "Z", "J", "L" }
-- 简化的踢墙：旋转失败时依次尝试这些水平/竖直偏移
local KICKS = { {0,0}, {-1,0}, {1,0}, {-2,0}, {2,0}, {0,1} }

-- ============================================================ 状态
local board          -- board[row][col] = 方块名 或 nil
local piece          -- { name, rot, col, row }
local nextName
local bag = {}
local score, lines, level
local gameOver
local fallTimer, softDropTimer, lockTimer, dasTimer, dasDir
local prevKeys = {}
local hudDirty       -- 分数/游戏状态变化了，等下一帧同步到 UI

-- 渲染用实体池（固定数量，运行中只切换显示和颜色）
local cellEntities    = {}   -- cellEntities[row][col]
local previewEntities = {}   -- previewEntities[j][i]，4x4
local shown           = {}   -- 记录每个实体当前显示的颜色名，避免重复发消息

-- ============================================================ 工具
local function cell_position(col, row)
    return vec3.new(col - 4.5, row + 0.5, 0)
end

-- 分数/行数/等级/GameOver 同步到场景 UI（GameUI = gaming_local.ui 的视图实例名）。
-- GameOver 文案资产里是空串，由这里写入，避免文档加载前的闪现。
-- 界面文档可能晚于脚本加载：失败时返回 false，由调用方下一帧重试。
local function update_hud()
    if not (Tetris and Tetris.set_ui_text) then
        return false
    end
    if not Tetris.set_ui_text("GameUI", "ScoreValue", tostring(score)) then
        return false
    end
    Tetris.set_ui_text("GameUI", "LinesValue", tostring(lines))
    Tetris.set_ui_text("GameUI", "LevelValue", tostring(level))
    Tetris.set_ui_text("GameUI", "GameOverText", gameOver and "GAME OVER" or "")
    Tetris.set_ui_text("GameUI", "GameOverHint", gameOver and "PRESS  R  TO  RESTART" or "")
    return true
end

local function make_cell(pos)
    local e = World.create_entity()
    e:set_position(pos)
    Render.attach_model(e, "DefaultCube")
    e:set_visible("model", false)
    shown[e] = false
    return e
end

-- name 为方块名时显示并上色，为 nil 时隐藏；状态没变就不发消息
local function show(e, name)
    if shown[e] == (name or false) then
        return
    end
    shown[e] = name or false
    if name then
        e:set_color(COLORS[name])
        e:set_visible("model", true)
    else
        e:set_visible("model", false)
    end
end

local function gravity_interval()
    return math.max(0.05, 0.8 - (level - 1) * 0.07)
end

-- 7-bag：每 7 个方块里每种各出现一次
local function next_from_bag()
    if #bag == 0 then
        for i, n in ipairs(PIECE_NAMES) do bag[i] = n end
        for i = #bag, 2, -1 do
            local j = math.random(i)
            bag[i], bag[j] = bag[j], bag[i]
        end
    end
    return table.remove(bag)
end

local function cells_of(name, rot, col, row)
    local result = {}
    for i, off in ipairs(SHAPES[name][rot]) do
        result[i] = { col + off[1], row + off[2] }
    end
    return result
end

local function fits(name, rot, col, row)
    for _, c in ipairs(cells_of(name, rot, col, row)) do
        local x, y = c[1], c[2]
        if x < 0 or x >= COLS or y < 0 then
            return false
        end
        if y < ROWS and board[y][x] then
            return false
        end
    end
    return true
end

-- ============================================================ 游戏逻辑
local function spawn_piece()
    local name = nextName
    nextName = next_from_bag()
    local p = { name = name, rot = 1, col = 4, row = SPAWN_ROW - 1 }
    if not fits(p.name, p.rot, p.col, p.row) then
        piece = nil
        gameOver = true
        hudDirty = true
        print(string.format("[Tetris] GAME OVER  score=%d lines=%d level=%d  (press R to restart)", score, lines, level))
        return
    end
    piece = p
    fallTimer, softDropTimer, lockTimer = 0, 0, 0
end

local function try_move(dc, dr)
    if piece and fits(piece.name, piece.rot, piece.col + dc, piece.row + dr) then
        piece.col = piece.col + dc
        piece.row = piece.row + dr
        lockTimer = 0
        return true
    end
    return false
end

local function try_rotate(dir)
    if not piece then return end
    local rot = (piece.rot - 1 + dir) % 4 + 1
    for _, k in ipairs(KICKS) do
        if fits(piece.name, rot, piece.col + k[1], piece.row + k[2]) then
            piece.rot = rot
            piece.col = piece.col + k[1]
            piece.row = piece.row + k[2]
            lockTimer = 0
            return
        end
    end
end

local function clear_lines()
    -- 先收集满行并记下原始行号（此时行还没下移），特效要用真实位置
    local fullRows = {}
    for row = 0, ROWS - 1 do
        local full = true
        for col = 0, COLS - 1 do
            if not board[row][col] then full = false break end
        end
        if full then fullRows[#fullRows + 1] = row end
    end

    if #fullRows == 0 then
        return
    end

    -- 消除特效：整行一起碎开（粒子沿该行出生、向外径向飞散）+ 行中心点光闪光，
    -- 颜色取该行格子的色调；四连消规模更大
    if Tetris and Tetris.clear_row_fx then
        for _, row in ipairs(fullRows) do
            local color = COLORS[board[row][0]] or vec3.new(1.0, 1.0, 1.0)
            Tetris.clear_row_fx(vec3.new(0, row + 0.5, 0.4), color, COLS, #fullRows >= 4 and 2.0 or 1.0)
        end
    end

    -- 消除音效：按消除行数取 SFX 表，未配置的行数逐级回退（clear4 → clear3 → … → clear1）
    if Tetris and Tetris.play_sfx then
        local guid = resolve_clear_sfx(#fullRows)
        if guid then
            Tetris.play_sfx(guid)
        end
    end

    -- 按行号从大到小删（先删上面的行）：下面的行不受影响，删除语义始终成立。
    -- 若从小行号删，删除会把"上面的满行"整体下移搬进被删的槽位，
    -- 多行同时满时后面的满行会逃过删除（症状：4 行全满只消掉 2 行，剩余的满行
    -- 要等下一次锁定才被逐个检出）。特效用的原始行号在删除前已采集，不受影响。
    table.sort(fullRows, function(a, b) return a > b end)
    for _, row in ipairs(fullRows) do
        for r = row, ROWS - 2 do
            for col = 0, COLS - 1 do board[r][col] = board[r + 1][col] end
        end
        for col = 0, COLS - 1 do board[ROWS - 1][col] = nil end
    end

    lines = lines + #fullRows
    score = score + LINE_SCORE[#fullRows] * level
    level = math.floor(lines / LINES_PER_LEVEL) + 1
    hudDirty = true
    print(string.format("[Tetris] cleared %d  score=%d lines=%d level=%d", #fullRows, score, lines, level))
end

local function lock_piece()
    for _, c in ipairs(cells_of(piece.name, piece.rot, piece.col, piece.row)) do
        if c[2] >= ROWS then
            -- 锁定时有格子在可见区上方：判负
            piece = nil
            gameOver = true
            hudDirty = true
            print(string.format("[Tetris] GAME OVER  score=%d lines=%d level=%d  (press R to restart)", score, lines, level))
            return
        end
        board[c[2]][c[1]] = piece.name
    end
    piece = nil
    clear_lines()
    spawn_piece()
end

local function hard_drop()
    if not piece then return end
    local dropped = 0
    while fits(piece.name, piece.rot, piece.col, piece.row - 1) do
        piece.row = piece.row - 1
        dropped = dropped + 1
    end
    score = score + dropped * 2
    hudDirty = true
    lock_piece()
end

local function reset_game()
    board = {}
    for row = 0, ROWS - 1 do board[row] = {} end
    bag = {}
    score, lines, level = 0, 0, 1
    gameOver = false
    hudDirty = true
    dasTimer, dasDir = 0, 0
    fallTimer, softDropTimer, lockTimer = 0, 0, 0
    nextName = next_from_bag()
    spawn_piece()
    print("[Tetris] new game")
end

-- ============================================================ 输入
local function pressed(name)
    return self:is_key_down(name)
end

-- 本帧刚按下（上一帧没按）
local function just_pressed(name)
    return pressed(name) and not prevKeys[name]
end

local TRACKED_KEYS = { "A", "D", "W", "S", "SPACE", "R" }

local function save_keys()
    for _, k in ipairs(TRACKED_KEYS) do prevKeys[k] = pressed(k) end
end

-- 左右移动：刚按下立即移动一格，按住超过 DAS_DELAY 后每 DAS_REPEAT 移动一格
local function handle_horizontal(dt)
    local dir = 0
    if pressed("A") and not pressed("D") then dir = -1 end
    if pressed("D") and not pressed("A") then dir = 1 end

    if dir == 0 then
        dasDir, dasTimer = 0, 0
        return
    end
    if dir ~= dasDir then
        dasDir, dasTimer = dir, 0
        try_move(dir, 0)
        return
    end
    dasTimer = dasTimer + dt
    while dasTimer >= DAS_DELAY do
        try_move(dir, 0)
        dasTimer = dasTimer - DAS_REPEAT
    end
end

-- ============================================================ 渲染
local function render()
    local active = {}
    if piece then
        for _, c in ipairs(cells_of(piece.name, piece.rot, piece.col, piece.row)) do
            if c[2] < ROWS then
                active[c[2] * COLS + c[1]] = piece.name
            end
        end
    end
    for row = 0, ROWS - 1 do
        for col = 0, COLS - 1 do
            show(cellEntities[row][col], active[row * COLS + col] or board[row][col])
        end
    end

    -- 预览区：把下一个方块的状态 1 画在 4x4 网格里
    local preview = {}
    if nextName and not gameOver then
        for _, off in ipairs(SHAPES[nextName][1]) do
            preview[(off[2] + 2) * 4 + (off[1] + 1)] = nextName
        end
    end
    for j = 0, 3 do
        for i = 0, 3 do
            show(previewEntities[j][i], preview[j * 4 + i])
        end
    end
end

-- ============================================================ 回调
function OnCreate()
    if not World or not World.create_entity or not Render then
        print("[Tetris] missing World/Render script API, script disabled")
        return
    end

    for row = 0, ROWS - 1 do
        cellEntities[row] = {}
        for col = 0, COLS - 1 do
            cellEntities[row][col] = make_cell(cell_position(col, row))
        end
    end
    for j = 0, 3 do
        previewEntities[j] = {}
        for i = 0, 3 do
            local pos = vec3.new(PREVIEW_CENTER.x - 1.5 + i, PREVIEW_CENTER.y - 1.5 + j, 0)
            previewEntities[j][i] = make_cell(pos)
        end
    end

    reset_game()
    render()
end

function OnUpdate(dt)
    if not board then
        return
    end

    -- 分数/GameOver 变化时同步 UI（界面文档加载失败会返回 false，下一帧重试）
    if hudDirty then
        hudDirty = not update_hud()
    end

    if gameOver then
        if just_pressed("R") then
            reset_game()
        end
        save_keys()
        render()
        return
    end

    if just_pressed("W") then try_rotate(1) end
    if just_pressed("SPACE") then
        hard_drop()
        save_keys()
        render()
        return
    end
    handle_horizontal(dt)
    
 
    -- 下落：正常重力与软降独立计时，互不暂停
    local soft = pressed("S")

    -- 1. 正常重力：始终运行
    fallTimer = fallTimer + dt
    local gravity = gravity_interval()

    while piece and fallTimer >= gravity do
        fallTimer = fallTimer - gravity

        if not try_move(0, -1) then
            fallTimer = 0
            break
        end
    end

    -- 2. 软降：按住 S 时独立运行
    if soft then
        softDropTimer = softDropTimer + dt

        while piece and softDropTimer >= SOFT_DROP_STEP do
            softDropTimer = softDropTimer - SOFT_DROP_STEP

            if try_move(0, -1) then
                score = score + 1
                hudDirty = true
            else
                softDropTimer = 0
                break
            end
        end
    else
        softDropTimer = 0
    end


    -- 落地缓冲：贴地后 LOCK_DELAY 内仍可移动/旋转，期间成功移动会重置计时
    if piece and not fits(piece.name, piece.rot, piece.col, piece.row - 1) then
        lockTimer = lockTimer + dt
        if lockTimer >= LOCK_DELAY then
            lock_piece()
        end
    end

    save_keys()
    render()
end

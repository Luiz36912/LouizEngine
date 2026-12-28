-- Script da partida: vale para todos os jogadores.
local menu = require("menu")
local score = require("score")
local flat = require("flat")

local maxBalls = 40
local throwSeconds = 0.6
local balls = {}
local nextThrow = {}

local function start(player)
    menu.start(player)
    if world.scene() == "platformer.json" then flat.enter(player) else player.Model.color = score.color(player) end
    player.Label = {text = player.name, height = 1.45}
    score.add(player, 0)
end

-- Quem já estava aqui quando os scripts recomeçaram.
for _, player in world.players() do start(player) end

onPlayerJoin = start

-- Uma cena começou. Os jogadores são os mesmos; bolas, moedas e a coroa ficaram na anterior.
function onSceneStart(scene)
    balls = {}
    for _, player in world.players() do
        if scene == "platformer.json" then
            flat.enter(player)
        elseif player.Sprite then
            flat.leave(player)
            menu.camera(player)
        end
    end
    score.refresh()
    if scene ~= "cave.json" then return end
    for i = 1, 10 do
        local angle = i / 10 * 2 * math.pi
        world.create("coin.json", {Transform = {position = {math.cos(angle) * 6, 1.4, math.sin(angle) * 6}}})
    end
end

function onPlayerLeave(player)
    nextThrow[player] = nil
    score.forget(player)
end

function onClick(player, action, fields)
    if menu.click(player, action, fields) then score.refresh() end
end

local function throw(player)
    local is2d = player.Character.flat
    local way = player.look
    if is2d and player.cursor then way = vector.normalize(player.cursor - player.position) end
    local ball = world.create({
        Transform = {position = player.position + way * 1.5 + vector.create(0, if is2d then 0.3 else 1, 0), scale = vector.one * 0.7},
        Model = {asset = "models/ball.glb"},
        Body = {motion = "dynamic", shape = "sphere", mass = 8, bounce = 0.6, flat = is2d, hitSound = "sounds/hit.wav"},
    })
    ball.velocity = way * 22 + vector.create(0, 6, 0)
    table.insert(balls, ball)
    if #balls > maxBalls then
        local oldest = table.remove(balls, 1)
        if oldest.alive then oldest:destroy() end
    end
end

function onStep()
    local now = world.time()
    for _, player in world.players() do
        local wait = math.max((nextThrow[player] or 0) - now, 0)
        ui.set("throwReady", 1 - wait / throwSeconds, player)
        if player:pressed("throw") and wait == 0 then
            throw(player)
            if player.Sprite then player:playFrames(13, 3) else player:play("Throw", "Spine") end -- as pernas continuam andando
            nextThrow[player] = now + throwSeconds
        end
        -- Dança até andar.
        if player:pressed("dance") and player.Model then player.Animation = {clip = "Dance"} end
        local animation = player.Animation
        if animation and animation.clip ~= "" and vector.magnitude(player.move) > 0 then animation.clip = "" end
        if player:pressed("menu") then ui.show("menu", player) end
        if player:pressed("score") then ui.show("score", player) end
        if ui.isOpen("score", player) and not player:down("score") then ui.hide("score", player) end
    end
end

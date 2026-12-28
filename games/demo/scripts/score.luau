-- Módulo: os scripts que o pedem com require("score") compartilham os mesmos dados.
local colors = {"#0D69AC", "#C4281C", "#F5CD30", "#4B974B", "#DA8541", "#923978"}
local points = {}
local score = {}
local crown = nil
local leader = nil

function score.color(player)
    return colors[(player.Player.number - 1) % #colors + 1]
end

-- Coroa na cabeça de quem tem mais moedas.
local function giveCrown(player)
    if player == leader and crown and crown.alive then return end
    if crown and crown.alive then crown:destroy() end
    leader = player
    crown = nil
    if not player then return end
    local height = if player.Sprite then 1.05 else 0.46 -- a imagem não tem a parte "Head": conta do meio dela
    crown = world.create({Transform = {position = {0, height, 0}}, Model = {asset = "models/crown.glb"}})
    crown:attach(player, "Head")
end

-- Atualiza o placar de todos, do maior para o menor.
function score.refresh()
    local list = {}
    for player, coins in points do
        table.insert(list, {name = player.name, coins = coins, color = score.color(player), number = player.Player.number})
    end
    table.sort(list, function(a, b)
        if a.coins ~= b.coins then return a.coins > b.coins end
        return a.number < b.number
    end)
    ui.set("players", list)
    local best = nil
    for player, coins in points do
        if coins > 0 and (not best or coins > points[best] or (coins == points[best] and player == leader)) then best = player end
    end
    giveCrown(best)
end

function score.add(player, amount)
    -- As moedas ficam guardadas entre partidas.
    points[player] = (points[player] or save.get("coins", player) or 0) + amount
    save.set("coins", points[player], player)
    ui.set("coins", points[player], player)
    score.refresh()
end

function score.forget(player)
    points[player] = nil
    score.refresh()
end

return score

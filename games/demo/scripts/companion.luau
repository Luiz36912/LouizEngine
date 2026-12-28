-- Segue o jogador mais próximo, até onde enxerga; sem ninguém por perto, volta para o lugar dela.
local home = entity.position - vector.create(0, 1, 0)

local function nearest()
    local best, distance = nil, values.sees
    for _, player in world.players() do
        local away = vector.magnitude(player.position - entity.position)
        if away < distance then best, distance = player, away end
    end
    return best, distance
end

while true do
    local player, away = nearest()
    if player then
        if away > values.distance + 1 then entity:walkTo(player, {distance = values.distance}) end
    elseif not entity.walking and vector.magnitude(entity.position - home) > 2 then
        entity:walkTo(home, {speed = 2.2})
    end
    wait(0.3)
end

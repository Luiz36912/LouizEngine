-- Poeira nas rodas quando anda na terra, que é o chão 2 do terreno.
local dust = {rate = 70, life = 1.4, speed = 0.8, spread = 60, area = {1.6, 0, 3.4}, drag = 0.6, size = 0.4, endSize = 1.6,
              color = "#D8C0A0", endColor = "#E0D0B8", opacity = 0.5}

local function raiseDust()
    local spot = vector.magnitude(entity.velocity) > 5 and world.terrainAt(entity.position)
    local dusty = spot and spot.ground == 2 and entity.position.y - spot.height < 1.5 or false
    if dusty ~= (entity.Particles ~= nil) then entity.Particles = if dusty then dust else nil end
end

-- O motor: liga com alguém no volante, e o tom acompanha a velocidade.
local gears = {8, 15, 23, 32}

local function pitch(speed)
    local low = 0
    for _, high in gears do
        if speed < high then return 0.9 + 1.1 * (speed - low) / (high - low) end
        low = high * 0.72 -- a marcha seguinte começa com menos giro
    end
    return 2
end

function onStep()
    raiseDust()
    local driver = entity.driver
    if (driver ~= nil) ~= (entity.Sound ~= nil) then
        entity.Sound = if driver then {asset = "sounds/engine.wav", volume = 0.5, distance = 45, pitch = 0.9} else nil
    end
    if not driver then return end
    local tone = math.floor(pitch(vector.magnitude(entity.velocity)) * 20 + 0.5) / 20 -- em degraus, para não ocupar a rede
    if entity.Sound.pitch ~= tone then entity.Sound.pitch = tone end
end

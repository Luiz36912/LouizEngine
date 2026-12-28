-- Vai e volta values.path unidades. Pisada, some por um tempo; tocada de lado, manda a pessoa para o começo.
local home = entity.position
local way = 1
local flat = false

function onStep(seconds)
    if flat then return end
    local x = entity.position.x + way * 1.6 * seconds
    if x > home.x + values.path then way = -1 elseif x < home.x then way = 1 end
    entity.position = vector.create(x, home.y, home.z)
end

function onTouch(other)
    if flat or not other.isPlayer then return end
    if other.position.y - 1 < entity.position.y + 0.35 then
        other.position = world.find("Começo").position
        return
    end
    flat = true
    other.velocity = vector.create(0, 11, 0)
    entity:burst()
    entity.Sprite.frame, entity.Sprite.frames = 5, 1
    world.playSound("sounds/jump.wav", entity.position, 0.6)
    wait(0.6)
    entity.Sprite.opacity = 0
    wait(6)
    entity.Sprite.opacity = 1
    entity.Sprite.frame, entity.Sprite.frames = 1, 4
    flat = false
end

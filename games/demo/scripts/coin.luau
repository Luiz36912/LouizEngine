-- Some ao ser pega por um jogador e volta depois de values.seconds.
local score = require("score")

local color = entity.Model and entity.Model.color -- a da fase 2D é uma imagem
local taken = false

function onTouch(other)
    if taken or not other.isPlayer then return end
    taken = true
    score.add(other, 1)
    world.playSound("sounds/coin.wav", entity.position, 0.8)
    entity:burst()
    if color then entity.Model = nil else entity.Sprite.opacity = 0 end
    wait(values.seconds)
    if color then entity.Model = {color = color} else entity.Sprite.opacity = 1 end
    taken = false
end

-- Módulo: as mesmas pessoas, em 2D. A cena é vista de lado, e cada uma vira uma imagem.
local score = require("score")
local flat = {}
-- Claras: a imagem é multiplicada por elas.
local tints = {"#9CD0FF", "#FFA79C", "#FFF0A0", "#A8EBA8", "#FFCFA0", "#F0B4DC"}

function flat.enter(player)
    player.Model = nil
    player.Character.flat = true
    player.Character.radius = 0.4
    player.Character.jumpSpeed = 13
    player.Sprite = {image = "pixel/hero.png", columns = 8, rows = 6, width = 1.5, height = 2, color = tints[(player.Player.number - 1) % #tints + 1], layer = player.Player.number}
    player.SpriteGait = {idle = 1, idleFrames = 4, walk = 5, walkFrames = 6, jump = 11, fall = 12}
    player.Camera = {
        mode = "flat", pitch = 0, yaw = 0, distance = 15, minDistance = 9, maxDistance = 22, height = 1, delay = 0.35,
        low = {1, 0, 0}, high = {111, 24, 0},
    }
end

function flat.leave(player)
    player.Sprite = nil
    player.SpriteGait = nil
    player.Character.flat = false
    player.Character.radius = 0.5
    player.Character.jumpSpeed = 10
    player.Model = {asset = "models/person.glb", color = score.color(player), offset = {0, -1, 0}, rotation = {0, 180, 0}}
end

return flat

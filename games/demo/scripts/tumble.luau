-- Uma batida forte derruba esta pessoa; depois de um tempo, ela se levanta.
local down = false

function onTouch(other, place, speed)
    if down or speed < values.speed then return end
    down = true
    local away = entity.position - other.position
    away = vector.normalize(vector.create(away.x, 0, away.z) + vector.create(0, 0.2, 0))
    local height = place.y - entity.position.y
    entity.Ragdoll = {push = away * speed * 0.5, part = if height > 1.4 then "Head" elseif height > 0.8 then "Spine" else "Hips"}
    wait(values.seconds)
    entity.Ragdoll = nil
    down = false
end

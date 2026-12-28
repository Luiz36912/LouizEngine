-- Vai a cada um de values.points e descansa um pouco lá. O caminho, a engine acha: em volta dos muros, pela rampa...
local goal = 0
local trip = 0

function onArrive()
    wait(values.rest)
    goal = goal % #values.points + 1
    trip = trip % #values.speeds + 1
    entity:walkTo(values.points[goal], {speed = values.speeds[trip]})
end

onArrive()

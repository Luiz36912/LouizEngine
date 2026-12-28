-- Lança para cima o que encostar, a values.speed.
function onTouch(other)
    other.velocity = vector.create(other.velocity.x, values.speed, other.velocity.z)
    entity:burst()
    world.playSound("sounds/jump.wav", entity.position, 0.7)
end

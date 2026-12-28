-- Leva todos os jogadores para a cena values.scene.
function onTouch(other)
    if other.isPlayer then world.loadScene(values.scene) end
end

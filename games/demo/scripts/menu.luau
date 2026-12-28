-- Módulo: o menu de cada jogador. As telas estão em ui/.
local menu = {}

-- "Mirante" é uma entidade da cena: a câmera fica no lugar dela.
local cameras = {
    {id = "follow", label = "Seguir", rig = {}},
    {id = "first", label = "Olhos", rig = {mode = "first", height = 0.7, maxPitch = 80}},
    {id = "top", label = "De cima", rig = {turn = false, pitch = -70, yaw = 0, distance = 26}},
    {id = "fixed", label = "Mirante", rig = {mode = "fixed", target = "Mirante"}},
}

local function useCamera(player, chosen)
    local list = {}
    for _, camera in cameras do
        if camera.id == chosen and not player.Character.flat then player.Camera = camera.rig end -- em 2D, a cena manda
        table.insert(list, {
            id = camera.id,
            label = camera.label,
            color = if camera.id == chosen then "#2F6FDE" else "#3A404C",
        })
    end
    ui.set("cameras", list, player)
    save.set("camera", chosen, player)
end

function menu.camera(player)
    useCamera(player, save.get("camera", player) or "follow")
end

function menu.start(player)
    player.name = save.get("name", player) or player.name
    ui.set("name", player.name, player)
    menu.camera(player)
end

-- Devolve true se o nome mudou.
function menu.click(player, action, fields)
    if action == "close" then
        ui.hide("menu", player)
    elseif action == "settings" then -- as escolhas dessa tela não passam por aqui: docs/configuracoes.md
        ui.hide("menu", player)
        ui.show("settings", player)
    elseif action == "menu" then
        ui.hide("settings", player)
        ui.show("menu", player)
    elseif action == "video" then
        ui.hide("menu", player)
        ui.show("video", player)
    elseif action == "videoEnd" then -- terminou ou a pessoa pulou
        ui.hide("video", player)
    elseif action == "rename" and #fields.name > 0 then
        player.name = fields.name
        save.set("name", fields.name, player)
        player.Label.text = fields.name
        ui.set("name", fields.name, player)
        return true
    elseif string.sub(action, 1, 7) == "camera " then
        useCamera(player, string.sub(action, 8))
        ui.hide("menu", player)
    end
    return false
end

return menu

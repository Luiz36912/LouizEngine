# Personagens que acham o caminho

Qualquer entidade com `Character` anda, sobe degraus, cai e acompanha plataformas como um jogador. Os scripts só
dizem aonde ir; a engine acha o caminho e desvia de paredes e pessoas.

```json
{"networked": true, "components": {
  "Transform": {"position": [0, 1.02, 0]},
  "Model": {"asset": "models/person.glb", "offset": [0, -1, 0], "rotation": [0, 180, 0]},
  "Gait": {"walkSpeed": 2.2, "runSpeed": 8},
  "Character": {"speed": 5, "radius": 0.4, "height": 2},
  "Script": {"asset": "guard.luau"}}}
```
A posição é a do meio do corpo, como nos jogadores: veja [animacao.md](animacao.md). O corpo de colisão é criado sozinho.

```lua
-- guard.luau: persegue quem chega perto e depois volta.
local home = entity.position

while true do
    local target
    for _, player in world.players() do
        if vector.magnitude(player.position - entity.position) < 15 then target = player end
    end
    if target then entity:walkTo(target)
    elseif not entity.walking then entity:walkTo(home, {speed = 2}) end
    wait(0.3)
end
```

| | |
|---|---|
| `entity:walkTo(destination, {speed = 3, distance = 2})` | vai até um lugar ou uma entidade, mesmo que ela se mova. `speed` vai até `Character.speed`; `distance` para antes. As opções podem faltar |
| `entity:stop()` | para onde está |
| `entity.walking` | ainda está indo |
| `onArrive(reached)` | função do script dela, chamada quando chega; `false` se não havia caminho ou ficou presa |
| `world.findPath(from, to, {radius = 0.5, height = 2})` | os pontos por onde passar, ou `nil`; calcula na hora |

- Chamar `walkTo` de novo troca o destino sem parar. Em um ponto que não dá para alcançar, ela vai até o mais perto possível.
- O mapa conta o que barra e está parado: corpos `static`, os `dynamic` em repouso e os `kinematic` sem se mexer há meio
  segundo, como uma porta fechada. Quando algo muda, só aquele pedaço é refeito, e os caminhos também.
- Elevadores não entram nos caminhos: ninguém espera por um. Também não há pulos nem descidas maiores que um degrau.
- Uma passagem precisa ter umas 2,5 vezes o raio de `Character` de largura.
- Para ver por onde dá para andar, no editor: "Exibir", "Onde dá para andar". Vale o tamanho do personagem escolhido ou, sem
  nenhum, o do jogador.
- Cada tamanho diferente de `Character` tem o seu mapa: poucos tamanhos no jogo gastam menos.

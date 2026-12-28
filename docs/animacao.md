# Animação

As animações vêm dentro do `.glb`, com o nome que têm no Blender ou no pacote baixado. Valem esqueletos (até 4 ossos por
vértice) e objetos animados sem esqueleto, como uma porta. O editor mostra a animação na cena e lista os nomes.

## Personagem do jogador
Em `game.json`:
```json
"player": {
  "Model": {"asset": "models/person.glb", "offset": [0, -1, 0], "rotation": [0, 180, 0]},
  "Gait": {"idle": "Idle", "walk": "Walk", "run": "Run", "air": "Jump", "sit": "Sit", "walkSpeed": 2.2, "runSpeed": 8},
  "Character": {"speed": 10, "height": 2}
}
```
- `Model.offset`: o centro do jogador fica no meio do corpo, e a origem de quase todo personagem, nos pés. Use menos metade da altura.
- `Model.rotation`: a frente na engine é -Z, e a de quase todo `.glb`, +Z. Se ele andar de costas, use 180 em Y.
- `Gait` troca sozinho entre parado, andando, correndo, no ar e sentado. `walkSpeed` e `runSpeed` são as velocidades em que os pés
  de cada animação não escorregam. Serve também a entidades movidas por scripts.
- `Character.turnSpeed`: graus por segundo até olhar para onde anda. Com `speed` 0, a pessoa não vira: quem gira é o script, como ao mirar.
- `Character.steer`: os lados do direcional giram a pessoa e para a frente ela anda aonde está olhando, sem depender da câmera, como em jogos com
  câmeras fixas. `player.move` passa a ser `x` = giro e `z` = para a frente.
- Um material chamado `Tint` no `.glb` faz `Model.color` pintar só ele, como a camisa. Sem ele, a cor vale para o modelo todo.

## Escolher uma animação
```lua
entity.Animation = {clip = "Dance"}            -- repete; vale no lugar do Gait
entity.Animation.clip = ""                     -- volta ao Gait
entity.Animation = {clip = "Open", loop = false} -- para no fim
entity:play("Throw")                           -- uma vez, por cima do que estiver tocando
entity:play("Throw", "Spine")                  -- só do nó "Spine" para cima: as pernas continuam andando
```
| Campo de `Animation` | |
|---|---|
| `clip`, `speed`, `loop` | animação, velocidade (negativa toca ao contrário) e se repete |
| `blend` | segundos para passar da animação anterior a esta |
| `start` | de que segundo ela parte, como para trocar de passo no pé certo; com `speed` negativa, conta do fim |
| `again` | some 1 para a mesma animação começar de novo |
| `action`, `part`, `times` | preenchidos por `play` |

## Dar a pose pronta
Quando a posição de cada parte é calculada pelo próprio jogo, sem animação no arquivo:
```lua
local parts = npc:parts()                  -- a ordem das partes, cada uma antes das que dependem dela
local data = buffer.create(#parts * 7 * 4) -- por parte: giro x y z w e lugar x y z, em f32
function onStep()
    -- ... buffer.writef32(data, ...)
    npc:pose(data)                         -- vale no lugar de Animation e Gait
end
npc:pose(data, {relative = true})          -- cada parte em relação à de cima; sem isto, todas em relação ao modelo
npc:pose(data, {cut = true})               -- troca de uma vez, sem passar pelas poses do meio
npc:pose()                                 -- volta à animação
```
- A ordem desce da raiz filho por filho, e não é a dos nós no arquivo. Se os seus dados vêm em outra ordem, ligue cada parte pelo nome.
- Com 4 números por parte, só o giro (`x y z w`), as partes continuam presas umas às outras como em repouso.
- Com 10 números por parte, os três últimos são o tamanho em cada eixo dela (`x y z`): 1 é o de repouso, e 0 não aparece. Em relação ao modelo, o
  tamanho vale só para aquela parte; com `relative`, passa também para as que dependem dela.
- `data` também pode ser um texto com os mesmos bytes ou uma lista de números.
- Até 57 partes com o lugar, ou 116 só com o giro. A que tem um tamanho só dela ocupa mais: se todas o têm, diferente em cada eixo, cabem 37.
- O lugar vai em 32 mil partes do mais distante: em um corpo de 2 m, menos de um décimo de milímetro.
- Dê uma pose a cada dois passos (30 por segundo), que é o ritmo em que elas saem para as pessoas. A tela passa de uma à outra aos poucos, junto com
  o movimento da entidade. Ao mudar de lugar com `teleport`, use também `cut` se a pose não tiver nada com a anterior.
- `Model.without`, `only` e `paint`, `Gaze`, `Material`, sombra e objetos presos valem por cima. O lugar de cada parte é o do nó no `.glb`, no espaço
  do modelo: `Model.offset` e `Model.rotation` vêm depois.

## Formas (morph targets)
São as "shape keys" do Blender: a malha inteira muda de feitio, como um rosto que sorri. Funcionam junto com o esqueleto, as animações e a pose de
`pose`, e também em um modelo sem esqueleto.
```lua
for _, name in npc:shapes() do print(name) end -- as do modelo, com o nome que têm no arquivo
npc:shape({Smile = 0.6, Blink = 1})            -- quanto de cada uma; as que não são ditas ficam em zero
npc:shape({0.6, 0, 1})                         -- idem, na ordem de npc:shapes(); também em um buffer de f32
npc:shape(data, {cut = true})                  -- troca de uma vez; sem isto, a tela passa de um peso ao outro aos poucos
npc:shape()                                    -- volta aos pesos do arquivo
```
- Até 64 por modelo, com peso de -8 a 8. As de mesmo nome em malhas diferentes andam juntas.
- Cada forma ocupa 16 bytes por vértice das malhas em que ela mexe.

## Virar a cabeça
```lua
npc.Gaze = {yaw = 40, pitch = 10} -- a cabeça ("Head") olha 40 graus para a esquerda dele e 10 para cima, por cima da animação
npc.Gaze = {part = "Turret", yaw = 90}
dog.Gaze = {part = "Neck, Neck2, Head", yaw = 60} -- várias partes dividem o giro, da primeira à última: o pescoço se curva
npc.Gaze = nil
```
Os ângulos são em relação ao corpo. Para acompanhar alguém, calcule-os a cada passo; o que depende daquela parte vai junto.

## Tirar, isolar e pintar partes
Só em modelos com esqueleto. As partes são os nós do `.glb`; cada texto vai até 100 letras.
```lua
npc.Model.without = "ArmL, Head"                -- some com as partes e com o que depende delas
npc.Model.only = "ArmL"                         -- só elas aparecem, com o que depende delas; bom para um braço que se soltou
npc.Model.paint = "ArmL=#600000, Head=#400000"  -- uma cor só delas, que multiplica a da imagem no lugar de toda luz; "*" = o modelo todo
npc.Model.paint = ""                            -- volta ao normal; idem as outras
npc:tint({Head = "#804020", ArmL = 0xC0C0C0})   -- uma cor para cada parte, que multiplica a dela como Model.color, e a luz continua valendo
npc:tint(colors)                                -- 0xRRGGBB por parte, na ordem de npc:parts(), em uma lista ou em um buffer de u32
npc:tint()                                      -- volta ao normal
```
Cada `tint` troca as cores de todas as partes: a que não é dita volta à do modelo. Para uma parte sumir ou aparecer aos poucos, use duas entidades com a
mesma pose: uma com `Model.without`, e outra com `Model.only` e `Material.opacity`.

## Saber onde está uma parte
```lua
for _, name in npc:parts() do print(name) end                -- os nomes, cada uma antes das que dependem dela
local place, angles = npc:partAt("HandR", "Throw", 0.4)      -- na cena, quando a animação "Throw" está em 0,4 segundo; sem ela, na pose de npc:pose() ou em repouso
world.create({Transform = {position = place, rotation = angles}, Model = {asset = "models/spark.glb"}})
```
Serve para soltar um objeto da mão, criar um efeito na ponta da espada ou saber o que ela alcança. A conta é feita na hora, com o arquivo do modelo: não
inclui a passagem de uma animação a outra (`blend`), `Gaze`, `Feet` nem `Ragdoll`.

## Prender um objeto
```lua
local sword = world.create({Transform = {position = {0, -0.1, 0}}, Model = {asset = "models/sword.glb"}})
sword:attach(player, "HandR") -- nome do nó no .glb; sem ele, prende ao modelo
sword.Attachment = nil        -- solta; defina a posição em seguida
```
O `Transform` passa a ser em relação à parte. Some junto com quem o segura. Na cena, ponha o objeto dentro do grupo do
personagem com `"Attachment": {"bone": "HandR"}`.

## Cair e pisar em degraus
`Ragdoll` e `Feet`: veja [corpos-e-pedacos.md](corpos-e-pedacos.md).

## Limites
- As animações são só aparência: a colisão não acompanha o movimento. Para saber onde está a mão, use `partAt`.
- Se a animação desloca o personagem, exporte-a no lugar ("in place"): quem o move é o jogo.
- Todas as animações de um modelo ficam no mesmo arquivo. As animações de formas são ignoradas: quem move as formas é o script.
- Um objeto que muda de forma ao animar ocupa a sombra e a área visível da maior pose.

# Scripts

Comportamento dos jogos em [Luau](https://luau.org), na pasta `scripts/` do jogo. Só o servidor executa (em jogo
sozinho, ele roda dentro do `client`); o resultado chega aos jogadores pela rede.

- **De uma entidade:** componente `"Script": {"asset": "coin.luau", "values": {"seconds": 5}}`.
- **Da partida:** `"script": "game.luau"` em `game.json`.
- **Módulo:** arquivo que termina com `return valor`. `require("score")` devolve o mesmo valor a todos.

Abra com `client --game games/demo` para usar a pasta original, e não a cópia feita na compilação. Assim, ao salvar
um arquivo com o jogo aberto, os scripts recomeçam em até 1 segundo; o mundo fica como está. Erros aparecem no
console com arquivo e linha.

```lua
-- Some ao ser tocada e volta depois.
function onTouch(other)
    if not other.isPlayer or not entity.Model then return end
    entity.Model = nil
    wait(values.seconds)
    entity.Model = {color = "#F5CD30"}
end
```

## Funções que a engine chama
O arquivo inteiro executa uma vez, quando a entidade surge. Depois:

| Função | Quando |
|---|---|
| `onStep(seconds)` | a cada passo, 60 vezes por segundo; não pode usar `wait` |
| `onTouch(other, position, speed)` | algo encostou no `Body` da entidade |
| `onPlayerJoin(player)`, `onPlayerLeave(player)` | alguém entrou ou está saindo |
| `onSceneStart(name)` | uma cena começou, inclusive a primeira; veja [cenas.md](cenas.md) |
| `onPartLoad(part)`, `onPartUnload(part)` | uma parte do mundo apareceu; vai sumir. Veja [mundo-por-partes.md](mundo-por-partes.md) |
| `onArrive(reached)` | a entidade terminou de andar até onde `walkTo` mandou; veja [caminhos.md](caminhos.md) |
| `onSit(person, seat)`, `onStandUp(person, seat)`, `onJointBreak()` | alguém sentou ou saiu; a junta se rompeu; veja [juntas-e-veiculos.md](juntas-e-veiculos.md) |
| `onShatter()` | a entidade se quebrou e vai sair da cena; veja [corpos-e-pedacos.md](corpos-e-pedacos.md) |
| `onClick(player, action, fields)` | clique em uma tela do jogo; veja [interface.md](interface.md) |

## Disponível em todo script
| | |
|---|---|
| `entity` | a entidade dona; `nil` no script da partida |
| `values` | os valores da cena, só para leitura; listas de 3 números viram `vector` |
| `wait(seconds)` | pausa esta função; o jogo continua |
| `spawn(f, ...)` | executa `f` à parte; ela pode usar `wait` |
| `print(...)` | escreve no console |
| `vector.create(x, y, z)` | posição ou direção; aceita `+ - * /`, e há `vector.magnitude`, `vector.normalize`... |

## Entidades
| | |
|---|---|
| `position`, `rotation`, `scale` | `vector`; rotação em graus |
| `name`, `velocity` | |
| `forward`, `alive`, `isPlayer` | só leitura |
| `parent`, `entity:child("Porta")` | de quem ela está dentro; uma parte dela pelo nome, em qualquer nível. `nil` se não houver |
| `entity.Model.color = "#FF0000"` | campo de um componente; `nil` se ela não tiver o componente |
| `entity.Sound = {asset = "sounds/hum.wav"}` | inclui ou troca um componente; `nil` remove. Em `Sound`: `loop = false` toca uma vez, `paused = true` para no lugar, `distance = 0` se ouve igual em todo lugar; `music = true` também, no volume das músicas; `voice = true`, no das vozes |
| `entity.Material = {glow = 4}`, `entity.Light.intensity = 0` | aparência e luz mudam na hora, para todos |
| `entity.Material = {flowY = 0.5}`, `entity.Material.flowY = 0` | a textura corre sobre a peça, meia imagem por segundo para baixo; e para onde está. Para o lado, `flowX` |
| `entity.Studio = {ambient = vector.create(0.3, 0.3, 0.4), color1 = vector.one, toward1 = vector.create(0, -1, 0)}` | luz só dessa entidade, no lugar da luz da cena: a de todos os lados e até três com direção. Bom para quem anda por um cenário com a luz já pintada |
| `entity:destroy()` | |
| `entity:push(impulse)` | empurra um corpo `dynamic` |
| `entity:rotate(degrees)`, `entity:lookAt(point)` | |
| `entity:teleport(point, degrees)` | leva a outro lugar de uma vez. Com `position =`, quem joga vê a entidade deslizar até lá, o que serve para o que anda; com `teleport` ela some de um lugar e aparece no outro. O giro é opcional |
| `entity:showTo(ana)`, `entity:showTo({ana, caio})`, `entity:showTo()` | só estas pessoas a veem, ouvem o `Sound` dela e esbarram nela; sem nada, todas. O que está dentro dela ou preso a ela vai junto. Pode mudar a qualquer momento, e vale também para um jogador: ele some para os outros, mas não para si |
| `entity:play("Throw", "Spine")`, `entity:attach(player, "HandR")` | animação e objeto preso; veja [animacao.md](animacao.md) |
| `entity:parts()`, `entity:partAt("HandR", "Throw", 0.4)` | nomes das partes do modelo; lugar e giro de uma delas em um momento de uma animação; veja [animacao.md](animacao.md) |
| `entity:pose(data, {relative = true, cut = true})` | a pose inteira calculada pelo jogo, com o giro, o lugar e o tamanho de cada parte, no lugar da animação; sem nada, volta a ela; veja [animacao.md](animacao.md) |
| `entity:shapes()`, `entity:shape({Smile = 0.6})` | formas do modelo (morph targets) e quanto de cada uma; idem |
| `entity:tint({Head = "#804020"})` | uma cor para cada parte do modelo, que continua recebendo luz; idem |
| `entity:playFrames(5, 3)` | toca quadros de uma imagem; veja [2d.md](2d.md) |
| `entity:shatter(point, force)` | quebra em pedaços; veja [corpos-e-pedacos.md](corpos-e-pedacos.md) |
| `entity:burst()` | solta um jato de `Particles`; veja [particulas.md](particulas.md) |
| `entity:walkTo(place)`, `entity:stop()`, `entity.walking` | anda sozinha, achando o caminho; veja [caminhos.md](caminhos.md) |
| `entity:join(other, options)`, `entity.jointPosition` | liga a outro corpo: porta, corda, reboque; veja [juntas-e-veiculos.md](juntas-e-veiculos.md) |
| `person:sit(car)`, `person:standUp()`, `person.vehicle`, `car.driver`, `car:drive(gas, steer)` | assentos e veículos; idem |
| `entity:send("damage", 10)` | chama a função `damage(10)` do script dela, se houver |

Só mudam as entidades com `"networked": true`; as criadas por scripts já são assim.

**Jogadores** têm também `grounded`, `move` e `look` (direções) e `player:down("throw")` / `player:pressed("throw")`,
com as ações de `input.json`. Velocidade e pulo ficam em `player.Character`. De `velocity`, só a parte vertical dura.
Com `player.Character.ghost = true`, ele e os outros personagens se atravessam: em um corredor estreito, ninguém tranca ninguém.

`player.loading` é verdadeiro enquanto faltam modelos ou imagens do que essa pessoa vê: serve para só clarear a tela, depois de trocar de lugar, com tudo
no lugar.

`player.eye` é onde a câmera está e `player.pointer`, a direção do mouse na cena (ou o centro da tela, se ele estiver
preso). `player.cursor` é o ponto do mouse no plano do jogo, em 2D, ou no chão à altura dela. O que a pessoa está apontando:
```lua
local hit = world.raycast(player.eye, player.pointer * 100, player)
```

**Câmera:** `player.Camera`, com os campos abaixo. Pode mudar a qualquer momento; o começo fica em `player` de `game.json`.

| Campo | |
|---|---|
| `mode` | `follow`: em volta do alvo. `first`: nos olhos dele. `fixed`: no lugar e na direção do alvo. `flat`: reta, para 2D |
| `target` | nome de uma entidade; vazio = o próprio jogador |
| `turn`, `captureMouse` | a pessoa pode girar; com o mouse preso e escondido (o padrão) ou, em `false`, segurando a ação `turnCamera`. Em `fixed`, só prende; em `flat`, não vale |
| `yaw`, `pitch`, `minPitch`, `maxPitch` | giro e inclinação iniciais e limites, em graus |
| `height`, `side` | altura do ponto observado, acima do centro do alvo; quanto ele fica para a direita, em `follow`, como sobre o ombro |
| `distance`, `minDistance`, `maxDistance` | só em `follow`; a roda do mouse anda entre os limites |
| `fieldOfView` | abertura, em graus |
| `near` | metros: nada mais perto que isso aparece. Serve para uma câmera fixa atrás de uma parede ou de um móvel; não vale em `flat` |
| `behind` | só em `follow`: ela fica às costas do alvo e gira com ele, com a inclinação de `pitch`; o mouse não vale |
| `room` | só em `follow`: a folga livre que ela pede acima e abaixo do seu caminho, para não espiar por um vão estreito. 0 = só o próprio caminho |
| `delay` | segundos que ela leva para chegar: em `flat`, até o alvo; em `follow`, até a distância, a altura, o lado, a abertura e o giro novos. 0 = na hora |
| `low`, `high` | só em `flat`, onde `distance` é quanto se vê de alto a baixo; veja [2d.md](2d.md) |

```lua
player.Camera = {turn = false, pitch = -70, distance = 26}      -- de cima
player.Camera = {mode = "first", height = 0.7}
player.Camera = {mode = "fixed", target = "Mirante"}            -- uma entidade da cena
```

**Câmera fixa que troca:** com a pessoa andando, a direção do comando continua a mesma depois da troca; soltar o comando, ou ficar parada como enquanto
uma porta abre, passa a valer a câmera nova.

**Mouse preso:** o jogo abre na frente e já prende o mouse; sem o foco da janela, a câmera não gira. Uma tela `modal` o solta, e o Esc também, se nenhuma
ação do jogo usar essa tecla. Volta a prender ao fechar a tela, com Esc de novo ou com um clique na cena, que não conta como ação do jogo.

## Mundo
| | |
|---|---|
| `world.create({Transform = {...}, Model = {...}})` | cria e devolve uma entidade |
| `world.create("torch.json", {Transform = {...}})` | cópia de um [objeto reutilizável](cenas.md), com o que ela tem de diferente |
| `world.loadScene("cave.json")`, `world.scene()` | troca a cena de todos no fim deste passo; nome da atual |
| `world.players()` | lista de jogadores |
| `world.online()` | outras pessoas podem entrar nesta partida; veja [online.md](online.md) |
| `world.find(name)`, `world.findAll(name)`, `world.with("Body")` | busca |
| `world.raycast(from, path, ignore)` | `{entity, position, normal, distance}` ou `nil` |
| `world.terrainAt(position)` | `{entity, height, normal, ground}` ou `nil`; veja [terreno.md](terreno.md) |
| `world.tileAt(position)` | `{entity, tile, kind, x, y}` ou `nil`; veja [2d.md](2d.md) |
| `world.findPath(from, to)` | pontos por onde passar ou `nil`; veja [caminhos.md](caminhos.md) |
| `world.playSound(asset, position, volume, player)` | `nil` em `position`: sem lugar, igual nos dois ouvidos, para menus e cenas; com `player`, só essa pessoa ouve. Com um `.srt` ao lado do som, mostra [legendas](videos.md) |
| `world.time()` | segundos de partida |
| `save.get`, `save.set`, `save.clear` | progresso que fica entre partidas; veja [progresso.md](progresso.md) |
| `ui.set`, `ui.show`, `ui.hide`, `ui.isOpen` | telas do jogo; veja [interface.md](interface.md) |
| `assets.read("data/map.bin", start, size)`, `assets.size("data/map.bin")` | um `buffer` com um arquivo de `assets/`, ou com um pedaço dele, até 128 MB por vez; quantos bytes ele tem, ou `nil` se não existir. A leitura é na hora: um arquivo grande segura a partida enquanto é lido |

## Limites e desempenho
- 1 segundo de processamento por chamada, 256 MB no total. Quem passa é interrompido com um erro.
- `onStep` que dá erro deixa de ser chamado até os scripts recomeçarem.
- `--!native` na primeira linha compila o arquivo para código nativo: ajuda em contas pesadas.
- Use `onStep` só no que muda sempre. Para girar ou ir e voltar, `Spin` e `Slide` são mais leves.

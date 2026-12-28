# Cenas e objetos reutilizáveis

## Objetos reutilizáveis
Um inimigo, uma porta, um poste: monte uma vez e use em qualquer cena. Mudou o original, mudam todas as cópias.

O original é um arquivo em `objects/`, no formato de uma cena com **uma única entidade na raiz**; as outras partes ficam
dentro dela. Na cena, a cópia guarda só o que tem de diferente:
```json
{"object": "torch.json", "components": {"Transform": {"position": [9, 0, 0]}}}
{"object": "portal.json", "components": {"Transform": {"position": [-18, 0, 19]}, "Script": {"values": {"scene": "cave.json"}}}}
{"object": "enemy.json", "networked": true, "components": {"Light": null}}
```
- Um campo que não está na cópia vem do original; `null` tira o componente.
- `values` de um script é um campo só: a cópia que o muda precisa trazer todos os valores.
- Só a raiz pode ser diferente em cada cópia; o que está dentro é igual em todas.
- Um original pode ter cópias de outros dentro dele, ou ser uma variação de outro (`"object"` na raiz).

**No editor**
| | |
|---|---|
| Criar um original | botão direito no objeto, na lista: **Tornar reutilizável...** |
| Pôr uma cópia na cena | arraste o arquivo de `objects`, ou **Criar > Objeto reutilizável** |
| Mudar o original | **Abrir o original**, ou dois cliques no arquivo; salve e volte à cena |
| Desfazer uma diferença | **Voltar ao original**, no componente |
| Deixar de ser cópia | **Separar do original** |

As cópias aparecem em azul na lista.

**Nos scripts**
```lua
local enemy = world.create("enemy.json", {Transform = {position = {0, 1, 5}}})
enemy:child("Olho").Light.intensity = 9 -- uma parte, pelo nome
```

## Várias cenas
Cada arquivo de `scenes/` é uma cena; `game.json` diz a primeira. No editor: **Arquivo > Abrir cena ou objeto** e **Nova
cena...**. F5 joga a que estiver aberta.

Um script troca a cena de todos com `world.loadScene`:
```lua
-- Portal: leva todos para outra cena.
function onTouch(other)
    if other.isPlayer then world.loadScene("cave.json") end
end
```
Na troca:
- **continuam** os jogadores (com seus componentes, menos o lugar), as telas abertas, o progresso e o script da partida, com
  as variáveis dele;
- **somem** todas as outras entidades, inclusive as criadas por scripts e as presas a jogadores, como um chapéu;
- os jogadores aparecem nos `Spawn` da cena nova, e a tela escurece até ela estar pronta.

Quem entra depois já cai na cena atual. Pedir a cena em que se está recomeça do zero.

O script da partida e os da cena podem ter `onSceneStart(name)`, chamada quando uma cena começa, inclusive a primeira:
```lua
function onSceneStart(name)
    if name == "cave.json" then
        for _, player in world.players() do player.position = world.find("Entrada").position end
    end
end
```
Para continuar de onde parou, guarde o nome com `save.set("scene", world.scene())` e, na primeira `onSceneStart`, abra-o com
`world.loadScene`.

A partida tem uma cena por vez: dois jogadores não podem estar em cenas diferentes. Em um mundo dividido em partes, cada um pode estar em um
lugar distante: veja [mundo-por-partes.md](mundo-por-partes.md).

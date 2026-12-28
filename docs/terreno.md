# Terreno
Chão com relevo, até quatro tipos de chão pintados, capim e cópias de modelos espalhadas, como árvores e pedras. A demonstração tem um vale:
dos quatro portais à esquerda de onde se começa, é o terceiro, contando do mais à frente.

## Criar e esculpir no editor
1. Menu "Criar", "Terreno", "Relevo...": nome, tamanho e se já nasce com morros. O arquivo fica em `assets/terrains`.
2. No painel "Terreno", ao lado de "Propriedades", escolha um pincel e arraste na cena.

| Pincel | |
|---|---|
| Erguer | com Shift, cava |
| Nivelar | leva tudo para a altura de onde o clique começou: estradas e bases de casas |
| Alisar, Ondular | tira ou cria irregularidades |
| Pintar chão | o tipo de 1 a 4 |
| Plantar | a planta de 1 a 4; com Shift, tira |

- Cada passada é um passo do Ctrl+Z. Ctrl+S grava a cena e o terreno.
- "Nenhum", Esc, W, E ou R voltam a escolher objetos.
- F5 joga com o relevo como está, mesmo sem salvar.
- O tamanho não muda depois de criado.

## Componentes
```json
{"components": {
  "Terrain": {"asset": "terrains/valley.terrain", "texture1": "textures/meadow.png", "cliff": 3},
  "Grass": {},
  "Body": {"shape": "terrain"}},
 "children": [
  {"components": {"Plants": {"asset": "models/tree.glb", "channel": 2, "spacing": 5.5},
                  "Body": {"shape": "plants", "size": [0.7, 4, 0.7]}}}]}
```
| | |
|---|---|
| `Terrain` | o arquivo e, para cada um dos quatro chãos, cor, textura e relevo. `cliff` é o chão que aparece sozinho no que é íngreme |
| `Grass` | capim onde a planta `channel` foi pintada. Só aparência |
| `Plants` | cópias de um modelo onde a planta `channel` foi pintada; `spacing` é a distância entre elas |
| `Body` com `"terrain"` | o relevo barra pessoas, carros e objetos |
| `Body` com `"plants"` | um cilindro em cada planta: `size` X é o diâmetro e Y, a altura |

`Grass` e `Plants` ficam na própria entidade do terreno ou dentro dela; use vários para misturar espécies. Do `Transform` do terreno só vale
a posição: ele não gira nem estica.

As plantas não são entidades: não ocupam a rede nem aparecem para os scripts. O lugar de cada uma sai de um sorteio que dá igual em todos os
computadores. Uma árvore que se possa derrubar é um objeto comum.

## Scripts
`world.terrainAt(position)` devolve `{entity, height, normal, ground}` do terreno acima ou abaixo do ponto, ou `nil`. `ground` é o chão que
mais aparece ali, de 1 a 4. A poeira do carro da demonstração usa isso.
```lua
local spot = world.terrainAt(entity.position)
if spot and spot.ground == 2 then print("na terra") end
```
Personagens que andam sozinhos contornam as plantas e as encostas íngremes: veja [caminhos.md](caminhos.md).

## Desempenho
- De perto, o chão tem todo o detalhe; a cada vez que a distância dobra, os quadrados também dobram, sem salto visível.
- O capim é calculado na placa de vídeo e fica mais ralo com a distância. `Grass.density` e `Grass.distance` são o que mais pesa; a qualidade
  baixa mostra um terço dele.
- `Plants.distance` limita quantas cópias são desenhadas. Prefira modelos simples: de longe eles não perdem detalhe.
- Tamanhos de 256 a 512 quadrados servem para a maioria dos jogos. O arquivo tem 4 bytes por ponto, mais a pintura: 0,4 MB em 256 e
  até cerca de 20 MB em 2048.

## Formato do arquivo
Números em little-endian; `n` = (`side` + 1)², em fileiras de X, da menor para a maior Z.

| | |
|---|---|
| `u32` | `0x54474E45` ("ENGT") |
| `u32` | versão: 1 |
| `u32` | `side`, quadrados por lado: potência de 2, de 64 a 2048 |
| `f32` | tamanho de cada quadrado, de 0,1 a 100 |
| `f32` × `n` | altura de cada ponto |
| 8 canais | os 4 chãos e as 4 plantas, um depois do outro: pares de bytes (repetições menos 1, valor) até completar `n` |

Cada quadrado são dois triângulos, divididos do canto de menor X e Z ao de maior. `tools/make_demo_assets.mjs` gera um arquivo assim.

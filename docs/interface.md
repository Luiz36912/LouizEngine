# Interface dos jogos

Cada arquivo `.json` da pasta `ui/` do jogo é uma tela: painel de pontos, placar, menu. O arquivo diz a aparência; os
scripts dão os valores, abrem, fecham e recebem os cliques. Com o jogo aberto pela pasta original
(`client --game games/demo`, ou o editor), um arquivo salvo vale em até 1 segundo.

```json
{
  "modal": true,
  "back": "close",
  "elements": [
    {"anchor": "center", "size": [320, 0], "padding": 24, "gap": 12, "color": "#1B1F27", "radius": 12, "children": [
      {"type": "text", "text": "Loja: você tem {coins} moedas"},
      {"items": "goods", "type": "button", "text": "{name}: {price}", "click": "buy {id}", "fill": "width"}
    ]}
  ]
}
```
```lua
function onPlayerJoin(player)
    ui.set("coins", 10, player) -- só para esta pessoa
    ui.set("goods", {{id = "sword", name = "Espada", price = 8}}) -- para todos, também quem entrar depois
end

function onClick(player, action, fields)
    if action == "close" then ui.hide("shop", player) end
    if action == "buy sword" then print(player.name) end
end
```

## Funções nos scripts
| | |
|---|---|
| `ui.set(name, value, player)` | número, texto, `true`/`false`, lista ou tabela; `nil` apaga. Um `buffer` serve só para as [figuras](#figuras) |
| `ui.show(screen, player)`, `ui.hide(screen, player)` | `screen` é o nome do arquivo, sem `.json` |
| `ui.isOpen(screen, player)` | |
| `function onClick(player, action, fields)` | chamada em todos os scripts; `fields` tem o texto dos campos da tela, e o número do controle deslizante que mudou |

Sem `player`, vale para todos. O valor de uma pessoa tem preferência sobre o de todos.

O servidor só aceita cliques em peças visíveis para aquela pessoa. Mesmo assim, confira as regras em `onClick`: se ela
tem moedas, se está perto. O texto dos campos é o que a pessoa quiser mandar.

## Tela
| Campo | |
|---|---|
| `open` | aparece desde o começo |
| `modal` | solta o mouse e pausa os comandos do personagem; as setas, o direcional do jogo (`move`), o Enter e o controle escolhem os botões; o primeiro já abre escolhido, e o último em que o mouse passou continua assim |
| `back` | em tela modal: a ação enviada por Esc, ○ (B) ou Options (Menu) |
| `keys` | em tela modal: outras ações de `input.json` e o que cada uma envia, como `{"run": "skip"}` |
| `accept` | em tela modal: a ação de `input.json` que também escolhe, como o Enter: `"use"` |
| `wrap` | em tela modal, com as setas: depois do último botão vem o primeiro |
| `music` | com ela aberta, quanto se ouve da música do jogo, de 0 a 1: `0.3` em um menu de pausa. Abaixa e volta aos poucos; os sons da própria tela não mudam |
| `order` | maior fica na frente |
| `sounds` | em tela modal: `{"move": "sounds/a.wav", "click": ..., "back": ...}`, ao passar de um botão a outro, escolher e voltar |
| `elements` | as peças |

## Peças
As medidas são em pontos: a tela tem sempre 720 de altura, em qualquer resolução (em janelas estreitas, a escala diminui).

| Campo | Em | |
|---|---|---|
| `type` | | `panel` (se faltar), `text`, `image`, `button`, `bar`, `slider`, `input`, `video` ou `quads` |
| `visible` | todas | `"{alive}"` ou `"!{alive}"`; some se der vazio, 0 ou `false` |
| `items` | todas | nome de uma lista: repete a peça para cada item |
| `anchor` | na tela ou em `free` | `topLeft`, `top`, `topRight`, `left`, `center`, `right`, `bottomLeft`, `bottom`, `bottomRight` |
| `position` | todas | deslocamento, para a direita e para baixo |
| `size` | todas | `[largura, altura]`; 0 = a do conteúdo. Em `image`, com uma das duas em 0, ela mantém a proporção |
| `fill` | todas | `width`, `height` ou `both`: ocupa o espaço que houver |
| `padding` | todas | espaço interno: um número ou `[x, y]` |
| `color` | todas | fundo, cor do texto, tinta da imagem ou parte cheia da barra; `#RRGGBB` ou `#RRGGBBAA` |
| `radius` | todas | cantos redondos |
| `align` | `panel`, `text`, `button` | `start`, `center` ou `end` |
| `layout`, `gap`, `children` | `panel` | `column`, `row` ou `free`; espaço entre os filhos; os filhos |
| `clip` | `panel` | esconde o que passar da borda, como em um mapa que rola |
| `text`, `textSize`, `font` | `text`, `button`, `input` | em `input`, `text` é a dica; `font` é um TTF ou OTF de `assets/`, ou uma [fonte de pontos](#fonte-de-pontos) |
| `shadow` | `text` | sombra, para ler sobre a cena |
| `textColor` | `button`, `input`, `slider` | em `slider`, a cor do marcador |
| `image`, `rotation` | `image` | PNG ou JPEG de `assets/`; giro em graus, no sentido do relógio |
| `quads`, `images`, `units` | `quads` | figuras feitas pelo script; veja [Figuras](#figuras) |
| `smooth` | `image`, `quads` | `false` mostra os pontos da imagem inteiros ao ampliar, sem misturar os vizinhos: para desenhos e fotos pequenas |
| `image`, `chosen` | `button`, `slider` | imagem atrás do texto e a que fica no lugar dela enquanto o botão é o escolhido |
| `left`, `right` | `button` | com ele escolhido, o que as setas para os lados enviam, em vez de passar a outro botão: serve para uma escolha entre várias. Com o mouse, o começo do botão envia `left`; o resto, `click` ou, sem ele, `right` |
| `focus` | `button`, `slider` | `"{here}"`: se for verdadeiro, é ele, e não o primeiro, que já vem escolhido quando a tela abre ou volta à frente, ou quando o que estava escolhido some, como ao trocar de aba |
| `hint` | `button`, `slider` | enquanto ele é o escolhido, este texto é o valor de `{@hint}`, em qualquer peça |
| `video`, `loop`, `volume`, `end` | `video` | AVI de `assets/`; repete; volume; o que `onClick` recebe no fim. Veja [videos.md](videos.md) |
| `value`, `max`, `background` | `bar`, `slider`; `value`, também `input` | quanto está cheia, de 0 a `max` (1 se faltar; em `slider`, 100); em `input`, o texto com que ele começa |
| `min`, `step` | `slider` | o começo (0 se faltar) e o passo (5 se faltar). Arrasta-se com o mouse; as setas para os lados andam um passo |
| `click` | `button`, `input`, `slider` | o que `onClick` recebe; em `input`, ao apertar Enter; em `slider`, a cada mudança. Os que começam com `@` não passam pelos scripts: `"@quit"` sai do jogo, `"@host"`, `"@join"` e `"@leave"` [trocam de partida](online.md), e os outros mudam as [configurações da pessoa](configuracoes.md) |
| `name`, `maxLength` | `input`; `name`, também `slider` | chave em `fields`; tamanho em bytes, até 200 (letras acentuadas usam 2) |

Textos, cores, imagens e números aceitam `{nome}`, até em `position` e `size`: `["{x}", 12]`; `{time.minutes}` entra em uma tabela e `{{` escreve uma chave. Dentro de
`items`, valem primeiro os campos do item, além de `{item}` (o próprio, se não for tabela) e `{index}` (1, 2, 3...).
`{on|true=Sim|false=Não}` troca cada valor por um texto; um último sem `=` serve para qualquer outro valor, e pode ser vazio: `"visible": "{tab|sound=1|}"` só mostra a peça
com `tab` em `sound`. Uma lista vale quantos itens tem: `"visible": "!{goods}"` serve para dizer que não há nada.
`{@volume}` e outros são as [escolhas da pessoa](configuracoes.md), neste computador; `{@hint}`, o que diz o botão escolhido (`hint`); `{@device}`, o que ela está usando agora: `keyboard`, `playstation`,
`xbox` ou `nintendo`. Serve para mostrar a tecla ou o botão certo: `"image": "botoes/{@device}/usar.png"`.

## Fonte de pontos
Letras desenhadas ponto a ponto, como as dos jogos antigos: um PNG com quadros iguais, um por letra, e um `.json` ao lado, que é o que vai em `font`:
```json
{"image": "ui/letters.png", "cell": [8, 16], "letters": "ABCDEFG 0123", "advance": 8}
```
`letters` diz de quem é cada quadro, da esquerda para a direita e de cima para baixo. A altura do quadro é a da linha: com `textSize` 32, cada ponto de um quadro de 16 tem
2 medidas. `advance` é quanto cada letra ocupa, em pontos (se faltar, a largura do quadro). As letras aparecem com as cores do PNG, multiplicadas pela cor do texto.
Se der, cada ponto tem um número inteiro de pixels, até um oitavo menor que o pedido, para todos saírem iguais; se não, só as bordas deles se misturam.

## Figuras
Uma peça `quads` mostra uma lista de figuras de quatro cantos que o script calcula e pode mudar até 30 vezes por segundo: mapas, miras, efeitos, telas
inteiras de jogos antigos.
```json
{"type": "quads", "quads": "{shapes}", "images": ["ui/map.png", "ui/icons.png"], "units": [320, 240], "size": [960, 720], "smooth": false}
```
`units` é o tamanho da peça nas medidas dos cantos; o que passar da borda não aparece. `color` multiplica tudo. O valor é um `buffer` com 52 bytes por
figura, da de trás para a da frente:

| Bytes | |
|---|---|
| 0, 12, 24, 36 | os cantos, de 12 bytes: `i16 x`, `i16 y`, em 1/16 de `units`, com `y` para baixo; `u16 u`, `u16 v`, em pontos da imagem; `u8 r, g, b, a` |
| 48 | `u16` imagem: 1 é a primeira de `images`; 0 é só a cor |
| 50 | `u8` mistura: 0 cobre, 1 soma, 2 subtrai do que está atrás. `a` é a força, nos três casos |
| 51 | `u8`: 1 faz a cor 128 valer 1, para clarear a imagem até quase o dobro; 0, a comum, em que 255 vale 1 |

A figura são dois triângulos: os cantos 1, 2, 3 e os 2, 4, 3. Para um retângulo: alto à esquerda, alto à direita, baixo à esquerda, baixo à direita.
```lua
local function corner(out, at, x, y, u, v, r, g, b, a)
    buffer.writei16(out, at, math.round(x * 16))
    buffer.writei16(out, at + 2, math.round(y * 16))
    buffer.writeu16(out, at + 4, u)
    buffer.writeu16(out, at + 6, v)
    for i, part in {r, g, b, a} do buffer.writeu8(out, at + 7 + i, part) end
end
local out = buffer.create(52) -- um retângulo de 32 × 16 com o começo da segunda imagem
corner(out, 0, 10, 20, 0, 0, 255, 255, 255, 255)
corner(out, 12, 42, 20, 32, 0, 255, 255, 255, 255)
corner(out, 24, 10, 36, 0, 16, 255, 255, 255, 255)
corner(out, 36, 42, 36, 32, 16, 255, 255, 255, 255)
buffer.writeu16(out, 48, 2)
ui.set("shapes", out, player)
```
- As contas são com os números da imagem, de 0 a 255, como em um editor de imagens: 128 coberto por preto com força 128 dá 64, e somar 64 dá 192.
- Até 1260 figuras por peça. Figuras seguidas com a mesma imagem e a mesma mistura custam menos.
- As imagens da lista são lidas aos poucos assim que a peça aparece; a que for usada antes disso é lida na hora.

## Texto sobre objetos
`entity.Label = {text = "Ana", height = 1.5}` mostra um texto acima da entidade, como o nome de um jogador.

## Limites
- Uma lista mostra até 200 itens e não rola.
- Cada valor vai até 16 KB; um `buffer`, até 64 KB. Só o que mudou é enviado, até 30 vezes por segundo.
- As telas são iguais no servidor e nos clientes: quem tiver arquivos diferentes não entra na partida.

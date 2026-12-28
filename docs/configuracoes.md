# Configurações da pessoa

Som, imagem, janela e legendas são escolhas de quem joga, e não da partida: ficam no computador dela, em
`preferences.json`, valem para todas as partidas e não passam pelo servidor. Uma tela do jogo mostra e muda cada uma pelo
nome, sem nenhum script:

```json
{"modal": true, "back": "close", "elements": [
  {"anchor": "center", "gap": 10, "children": [
    {"type": "button", "text": "Tela: {@fullscreen|true=cheia|false=janela}", "click": "@next fullscreen"},
    {"type": "button", "text": "Qualidade: {@quality|auto=automática|low=baixa|medium=média|high=alta}",
     "left": "@previous quality", "right": "@next quality"},
    {"type": "text", "text": "Volume: {@volume}%"},
    {"type": "slider", "name": "volume", "value": "{@volume}", "click": "@set volume"}
  ]}
]}
```

| Em `click`, `left` ou `right` | |
|---|---|
| `@next nome`, `@previous nome` | a próxima escolha, ou a anterior; em um número, um passo a mais ou a menos |
| `@set nome valor` | este valor: `@set quality high`, `@set vsync false`, `@set volume 70` |
| `@set nome` | em um controle deslizante com o mesmo `name`: o valor em que ele parou |
| `@language en`, `@language` | idioma das [legendas](videos.md); sem nada, o do sistema |
| `@quit` | sai do jogo |

`{@nome}` é o valor de agora:

| Nome | Valores | |
|---|---|---|
| `quality` | `auto`, `low`, `medium`, `high` | `auto` escolhe conforme a placa de vídeo. Trocar desfaz as cinco escolhas de acabamento |
| `smoothEdges`, `ambientOcclusion`, `bloom`, `indirectLight`, `reflections` | `true`, `false` | contornos suaves, cantos escurecidos, clarão em volta do que brilha, luz indireta e reflexos. Sem escolha, valem os da qualidade |
| `brightness` | 50 a 150 | claridade da imagem; as telas do jogo não mudam |
| `fullscreen` | `true`, `false` | tela cheia, na resolução do monitor. F11 também troca |
| `window` | `1600 x 900` | tamanho da janela; as escolhas são só as que cabem no monitor |
| `vsync` | `true`, `false` | espera o monitor: sem ela, mais quadros por segundo, e a imagem pode aparecer cortada |
| `volume`, `music`, `effects`, `voices` | 0 a 100 | tudo; músicas; efeitos; vozes e vídeos das telas |
| `subtitles` | `true`, `false` | [legendas](videos.md) |
| `mouse` | 20 a 300 | velocidade com que ele gira a câmera |
| `invertLook` | `true`, `false` | para cima vira para baixo |

- São vozes: os sons com legendas e os de um `Sound` com `voice = true`.
- No editor, a janela e a imagem são as do próprio editor; o som, as legendas e o mouse mudam.
- `client --quality`, `--language` e `--no-vsync` valem no lugar do que estava guardado.

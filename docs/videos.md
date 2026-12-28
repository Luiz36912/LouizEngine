# Vídeos e legendas

## Preparar o arquivo
A engine toca **AVI com imagem MJPG** (ou Cinepak, dos anos 90) e som WAV ou MP3. Outros formatos precisam ser convertidos,
por exemplo com o [ffmpeg](https://ffmpeg.org):
```
ffmpeg -i filme.mp4 -c:v mjpeg -q:v 4 -pix_fmt yuvj420p -c:a pcm_s16le -ar 48000 filme.avi
```
- `-q:v` vai de 2 (melhor e maior) a 31. Para diminuir a imagem, junte `-vf scale=1280:-2`.
- O arquivo fica maior que um MP4. Em troca, é livre de patentes, igual em todo computador e pode ser pulado para qualquer ponto.
- Guarde em `assets/`, por exemplo `assets/videos/filme.avi`.

O vídeo é lido e decodificado aos poucos, em segundo plano. O som dita o tempo: se o computador atrasar, a imagem pula quadros
e continua junto da fala.

## Na tela
Uma peça `video` em uma [tela](interface.md), que os scripts abrem e fecham como qualquer outra:
```json
{"modal": true, "order": 5, "back": "videoEnd", "elements": [
  {"fill": "both", "color": "#000000"},
  {"type": "video", "video": "videos/filme.avi", "fill": "both", "end": "videoEnd"}
]}
```
```lua
ui.show("video", player)

function onClick(player, action)
    if action == "videoEnd" then ui.hide("video", player) end -- terminou, ou a pessoa apertou Esc para pular
end
```
- `end` é o que `onClick` recebe quando o vídeo termina, ou se o arquivo não puder ser tocado: ninguém fica preso.
- A imagem mantém a proporção. A música para enquanto um vídeo com som está na tela.
- O vídeo recomeça cada vez que a tela abre. A partida não para: em jogos de uma pessoa, segure a ação nos scripts.

## Na cena
O componente `Video` mostra o vídeo no lugar da textura do `Model`, e o som sai dali:
```json
{"components": {
  "Transform": {"position": [0, 2, 0], "scale": [3.2, 1.8, 0.02]},
  "Model": {"asset": "cube"},
  "Material": {"glow": 0.6},
  "Video": {"asset": "videos/filme.avi", "loop": true, "volume": 0.6, "distance": 25}}}
```
| Campo | |
|---|---|
| `asset` | o arquivo |
| `loop` | recomeça sem parar; sem isso, fica no último quadro |
| `volume` | 0 a 1 |
| `distance` | a partir daqui não toca, não se ouve e não gasta nada |

No editor, arraste o `.avi` para cima de um objeto; ele toca durante o teste (F5). Com `Material.glow`, a tela brilha sozinha,
sem depender da luz do lugar. Cada pessoa vê do começo ao chegar perto; quem precisa ver junto usa a peça `video` na tela.

## Legendas
Um arquivo SRT com o mesmo nome, ao lado do vídeo **ou do som**:
```
1
00:00:01,000 --> 00:00:03,500
Quem está aí?
```
| Arquivo | Vale para |
|---|---|
| `falas/ana.en.srt` | `falas/ana.wav`, em inglês |
| `falas/ana.srt` | os outros idiomas |

- A pessoa as liga, desliga e escolhe o idioma nas [configurações](configuracoes.md).
- Não é preciso ligar nada: tocou, aparece. Vale para vídeos e para `world.playSound`, com a pessoa a até 40 unidades do som.
- O idioma é o do sistema, o de `client --language en` ou o escolhido no jogo. Salve em UTF-8.
- As marcas de estilo, como `<i>`, são ignoradas.

Cada pessoa escolhe em seu computador, e a escolha fica guardada:

| Em `click` | |
|---|---|
| `"@subtitles"` | liga e desliga |
| `"@language en"` | muda o idioma; `"@language"` volta ao do sistema |

`{@subtitles}` e `{@language}` valem nos textos e em `visible` das telas. Os scripts não recebem esses cliques.

## Conferência
`exporter --check` avisa se um vídeo não pode ser tocado ou se uma legenda tem um tempo errado, com o número da linha.

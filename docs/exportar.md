# Exportar um jogo

No editor: **Arquivo > Exportar jogo...** Ou, pelo terminal:
```
exporter --game games/demo --out export --server
```
Cria `export/<nome do jogo>/`, que funciona em outro computador sem instalar nada além do driver de vídeo:

| | |
|---|---|
| `<nome>.exe` | o jogo; no Linux, sem `.exe` |
| `<nome> Servidor.exe` | servidor dedicado, com `--server` |
| `game/` | cenas, scripts, telas e assets |
| `shaders/`, `fonts/`, `licenses.txt` | da engine; as licenças precisam acompanhar o jogo |

Compacte a pasta para enviar. Se o servidor já rodou nela, não envie `saves/`: tem o progresso das pessoas e a chave do servidor. Antes de exportar, compile a engine com `release`.

## Conferência
Um erro impede a exportação: cena, tela, vídeo ou legenda inválida, erro de sintaxe em script, arquivo citado que não existe. No que os scripts
citam, vira aviso. Também avisa se o nome difere em maiúsculas, o que falharia no Linux. `exporter --check` só confere.

Vão os tipos que a engine lê (`.json`, `.luau`, `.glb`, `.png`, `.wav`, `.mp3`, `.flac`, `.avi`, `.srt`, `.ttf`, `.otf`); projetos do Blender e
outros ficam de fora.

## Ajustes em `game.json`
| | |
|---|---|
| `"name"` | nome do programa, da pasta e da janela |
| `"id"` | pasta do progresso; veja [progresso.md](progresso.md) |
| `"multiplayer": false` | abre direto no jogo, sem a tela inicial. As telas do próprio jogo ainda podem [abrir uma partida ou entrar em outra](online.md) |
| `"maxPlayers": 4` | quantos cabem em uma partida aberta para outros; sem isto, 16 |
| `"variedSounds": false` | toca cada som sempre igual, sem mudar um pouco a altura a cada vez |

`icon.png`, na pasta do jogo, quadrado e de preferência 256 x 256, vira o ícone. O do arquivo `.exe` só muda ao exportar no Windows.

## Jogo exportado
Abre em uma tela com "Jogar sozinho", "Abrir partida para outros" e "Entrar em uma partida", que lista as da rede local e aceita um
endereço. As opções de `client --help` também valem. As mensagens ficam em `log.txt`, na pasta de dados da pessoa.

## Programa na própria pasta do jogo
`client` também abre o jogo cujo `game.json` está ao lado dele ou em `game`. `eng::addProgram`, em `exporter/exporter.h`, monta isso.
Quem guarda o jogo em `games/<nome>/game` roda dali: a compilação não o copia para `build`.

## Outro sistema
O exportador usa os programas da própria máquina. Para Linux a partir do Windows, compile no Linux e indique a pasta:
`exporter --programs pasta-com-client-e-server`.

## Limites
- Os arquivos do jogo ficam visíveis em `game/`, inclusive os scripts.
- O `.exe` não é assinado: o Windows pode mostrar "editor desconhecido" na primeira vez. Evitar isso exige um certificado pago.

# Louiz Engine (LE)

Engine para jogos 3D e 2D, em C++20 e Vulkan 1.3, com editor visual, scripts em Luau e jogo em rede. Versão 0.21.

![Pátio da demonstração: portais, caixas, bolas e personagens](docs/imagens/patio.jpg)

| | |
|---|---|
| ![Vale com capim, árvores e montanhas](docs/imagens/vale.jpg) | ![Caverna iluminada por tochas](docs/imagens/caverna.jpg) |

As imagens são do jogo de demonstração, em `games/demo`.

## O que ela faz
- **Editor visual:** monte a cena, teste com F5 e exporte o jogo.
- **Scripts em Luau:** o que você salva durante o teste já vale no jogo.
- **Um jogador ou vários:** sozinho, pela rede local ou pela internet, com servidor dedicado e conexão cifrada.
- **Gráficos:** sol e lâmpadas com sombra, luz indireta, reflexos, materiais, névoa, brilho e partículas.
- **Física:** corpos, juntas, veículos, corpos moles e coisas que se quebram.
- **Animação:** modelos `.glb` com esqueleto, misturas, pés que acompanham o chão e formas do rosto.
- **Mundos:** terreno com relevo e capim, e mapas grandes carregados por partes.
- **2D:** imagens, animação quadro a quadro e mapas de blocos.
- **E mais:** telas e menus, som no espaço, vídeos, legendas, progresso salvo, e controles de Xbox e PlayStation.

### Luz e reflexos
A engine desenha por rasterização. Não usa ray tracing por hardware nem path tracing, então não exige placa RTX.
- **Luz indireta:** pontos espalhados em volta da câmera medem a luz que bate nas coisas e a devolvem com a cor delas, em tempo real.
- **Reflexos:** a cena em volta da câmera vira um panorama com distâncias, e o shader segue o raio refletido dentro dele.

São aproximações, com limites conhecidos: veja [docs/luz-indireta.md](docs/luz-indireta.md).

## Sistemas
| | Situação |
|---|---|
| Windows 10 e 11 | em uso |
| Linux | código e scripts prontos, mas **ainda não compilado nem testado** |

É preciso uma placa com driver Vulkan 1.3 e um processador com AVX2 (Intel 2013+, AMD 2015+).

## Compilar
Precisa de CMake 3.28+, Ninja, Vulkan SDK e internet na primeira vez, para baixar as bibliotecas.

**Windows:** instale as Ferramentas de Build do Visual Studio 2022 (C++) e o SDK:
```powershell
winget install KhronosGroup.VulkanSDK
.\scripts\build.ps1 -Config release -Run
```

**Linux:** GCC 13+, ou Clang 17+ com a biblioteca padrão do GCC 13+, e o [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#linux). No Ubuntu 24.04:
```bash
sudo apt install build-essential cmake ninja-build pkg-config libx11-dev libxext-dev libxrandr-dev \
  libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev \
  libdecor-0-dev libegl-dev libdbus-1-dev libudev-dev libusb-1.0-0-dev
source <pasta do SDK>/setup-env.sh
scripts/build.sh release --run
```

A demonstração abre no fim. Os programas ficam em `build/release/bin`: `editor`, `client` (o jogo), `server` e `exporter`.

## Começar um jogo
1. Copie `games/demo` para `games/meujogo`.
2. Em `game.json`, troque `name` e `id`.
3. Abra no editor:
```powershell
.\build\release\bin\editor.exe --game games/meujogo
```
4. Para distribuir, use **Arquivo > Exportar jogo...** Quem recebe só precisa do driver de vídeo.

Um script, para dar uma ideia:
```lua
-- Portal: leva todos para outra cena.
function onTouch(other)
    if other.isPlayer then world.loadScene("cave.json") end
end
```

## Documentação
| | |
|---|---|
| [Manual](docs/manual.md) | comandos, controles, editor, componentes, módulos e regras do código |
| [Scripts](docs/scripts.md) | tudo o que um script pode fazer |
| [Cenas e objetos](docs/cenas.md) | várias cenas e objetos reutilizáveis |
| [Mundo por partes](docs/mundo-por-partes.md) | mapas grandes |
| [Terreno](docs/terreno.md) | relevo, capim e plantas |
| [Jogos 2D](docs/2d.md) | imagens e mapas de blocos |
| [Animação](docs/animacao.md) | personagens, poses e formas |
| [Corpos e pedaços](docs/corpos-e-pedacos.md) | pés no chão, corpos moles e coisas que se quebram |
| [Juntas e veículos](docs/juntas-e-veiculos.md) | portas, cordas, carros e assentos |
| [Caminhos](docs/caminhos.md) | personagens que andam sozinhos |
| [Luz indireta e reflexos](docs/luz-indireta.md) | como funcionam e os limites |
| [Partículas](docs/particulas.md) | fogo, fumaça e chuva |
| [Vídeos e legendas](docs/videos.md) | na tela ou na cena |
| [Interface](docs/interface.md) | menus, placar e barras |
| [Configurações](docs/configuracoes.md) | som, imagem e tela à escolha de quem joga |
| [Progresso](docs/progresso.md) | o que fica salvo |
| [Online](docs/online.md) | abrir partida, entrar, senha e servidor |
| [Exportar](docs/exportar.md) | gerar o jogo para distribuir |

## Pastas
| | |
|---|---|
| `engine/` | os módulos da engine, cada um com `include/` público e `src/` privado |
| `runtime/` | jogo, servidor, editor e exportador |
| `shaders/` | programas da placa de vídeo, em Slang |
| `games/demo/` | jogo de demonstração |
| `tests/` | testes automáticos: `.\scripts\build.ps1 -Test` ou `scripts/build.sh --test` |
| `docs/` | documentação |

## Licença
[Apache 2.0](LICENSE): use, modifique, distribua e venda, inclusive jogos fechados. Quem distribuir precisa manter a licença e o aviso do arquivo [NOTICE](NOTICE), que cita a Louiz Engine,
e dizer quais arquivos da engine modificou. Um jogo exportado já leva os dois em `licenses.txt`: basta não apagar esse arquivo.

Se puder, ponha também "Feito com Louiz Engine" nos créditos. Não é obrigatório.

## Bibliotecas de terceiros
| | Para quê | Licença |
|---|---|---|
| [Luau](https://luau.org) | scripts | MIT |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | física | MIT |
| [SDL3](https://libsdl.org) | janela, teclado e controles | zlib |
| [miniaudio](https://miniaud.io) | som | domínio público ou MIT-0 |
| [Monocypher](https://monocypher.org) | criptografia | BSD-2-Clause ou CC0 |
| [Dear ImGui](https://github.com/ocornut/imgui) | janelas do editor | MIT |
| Roboto | fonte | Apache 2.0 |

São baixadas ao compilar. O texto das licenças vai junto de cada jogo exportado, em `licenses.txt`.

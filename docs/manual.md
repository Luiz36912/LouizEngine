# Manual

Como usar, o editor, os componentes e como a engine é organizada por dentro. Para compilar, veja o [README](../README.md).

## Uso
| | Windows | Linux |
|---|---|---|
| Debug, com validação do Vulkan | `.\scripts\build.ps1 -Run` | `scripts/build.sh --run` |
| Otimizado | `.\scripts\build.ps1 -Config release -Run` | `scripts/build.sh release --run` |
| Só o servidor, sem GPU nem SDK | `.\scripts\build.ps1 -Config server` | `scripts/build.sh server` |
| Testes | `.\scripts\build.ps1 -Test` | `scripts/build.sh --test` |

### Jogar
| | |
|---|---|
| Sozinho | `client` |
| Abrir a partida para outros | `client --host` ou `server` |
| Entrar pela rede local | `client --lan` |
| Entrar por endereço | `client --join 192.168.0.5` |
| Escolher em uma tela inicial | `client --menu` |
| Pelas telas do próprio jogo | botões com `@host` e `@join`: [online.md](online.md) |

Rede local: libere no firewall as portas UDP 27600 (partida) e 27601 (busca). Pela internet, quem hospeda
também precisa redirecionar a 27600 no roteador. A conexão é cifrada. Senha, banimento e código do servidor:
[online.md](online.md).

Qualidade dos gráficos: `client --quality low`, `medium` ou `high`. Sem a opção, placa de vídeo dedicada usa `high` e
integrada, `low`. No editor, menu "Exibir".

Idioma das legendas: `client --language en`. Sem a opção, o do sistema.

Outras opções: `client --help` e `server --help`.

### Controles
| Ação | Teclado e mouse | Controle (PS4, PS5, Xbox) |
|---|---|---|
| Mover | WASD ou setas | analógico esquerdo |
| Pular | Espaço | X (A) |
| Jogar uma bola (demonstração) | F | □ (X) |
| Girar a câmera | botão direito do mouse | analógico direito |
| Aproximar a câmera | roda do mouse | |
| Dançar (demonstração) | G | R1 (RB) |
| Entrar no carro e sair (demonstração) | E | ○ (B) |
| Dirigir (demonstração) | WASD ou setas; Espaço é o freio de mão | analógico esquerdo, R2 e L2 (RT e LT); X (A) é o freio de mão |
| Menu e placar (demonstração) | Esc; Tab | Options (Menu); Create (View) |
| Testar vibração e luz | | △ (Y) |

Com `--fly` a câmera fica livre: E / Q ou R2 / L2 sobe e desce, Shift ou L1 acelera, a roda muda a velocidade.

Teclas e botões ficam em `input.json`, na pasta do jogo: cada ação aceita várias teclas e botões.

## Editor
`.\build\release\bin\editor.exe`, a partir da pasta do projeto, edita `games/demo`; com `--game PASTA`, outro jogo.

| | |
|---|---|
| Escolher | clique na cena ou na lista; Ctrl e Shift escolhem vários |
| Mover, girar, mudar a escala | W, E, R e arraste as alças; "Encaixe" anda em passos fixos |
| Câmera | botão direito + mouse e WASD, Q e E; botão do meio desliza; roda aproxima; F vai até a seleção |
| Agrupar e ordenar | arraste na lista: no meio de uma linha entra no grupo, nas bordas muda a ordem |
| Várias cenas | "Arquivo" abre e cria; dois cliques em um arquivo de `scenes` também abrem |
| Objetos reutilizáveis | botão direito em um objeto: "Tornar reutilizável..."; veja [cenas.md](cenas.md) |
| Mundo em partes | "Criar", "Parte do mundo"; dois cliques abrem a parte; veja [mundo-por-partes.md](mundo-por-partes.md) |
| Usar um arquivo | arraste um `.glb`, um objeto de `objects` ou uma cena para a cena; imagem, som, vídeo ou script, para cima de um objeto |
| Terreno | "Criar", "Terreno" e o painel "Terreno", com os pincéis; veja [terreno.md](terreno.md) |
| Jogos 2D | "2D", na barra de cima, e o painel "Blocos"; veja [2d.md](2d.md) |
| Ver por onde dá para andar | "Exibir", "Onde dá para andar"; veja [caminhos.md](caminhos.md) |
| Desfazer, refazer, duplicar, apagar, salvar | Ctrl+Z, Ctrl+Y, Ctrl+D, Delete, Ctrl+S |
| Testar | F5 joga a cena aberta como está, sem salvar; Esc solta o teclado; F5 para |

Scripts salvos durante o teste valem em até um segundo. O teste é de um jogador; para jogar em rede, use o `client`.

## Jogos
Um jogo é uma pasta em `games/` com `game.json`, `input.json`, `icon.png` (opcional), `scenes/`, `objects/`, `scripts/`, `ui/` e `assets/` (modelos
`.glb` com imagens PNG ou JPEG, texturas PNG ou JPEG, sons WAV, MP3 ou FLAC, vídeos AVI, legendas SRT, terrenos e mapas de blocos). Em `game.json`, `player` lista os componentes de
cada jogador, inclusive a câmera. Os scripts estão explicados em [scripts.md](scripts.md) e as telas (menus, placar,
barras), em [interface.md](interface.md). Som, imagem, tela cheia e legendas, à escolha de quem joga:
[configuracoes.md](configuracoes.md). Personagens e animações: [animacao.md](animacao.md).
Personagens que andam sozinhos: [caminhos.md](caminhos.md).
Portas, cordas, carros e assentos: [juntas-e-veiculos.md](juntas-e-veiculos.md).
Corpos moles, pés no chão e coisas que se quebram: [corpos-e-pedacos.md](corpos-e-pedacos.md).
Relevo, capim e árvores: [terreno.md](terreno.md).
Imagens, mapas de blocos e câmera reta: [2d.md](2d.md).
Vídeos, na tela ou na cena, e legendas: [videos.md](videos.md).
Várias cenas e objetos reutilizáveis: [cenas.md](cenas.md).
Mundos grandes: [mundo-por-partes.md](mundo-por-partes.md).
Guardar o progresso: [progresso.md](progresso.md). Gerar o jogo para distribuir: [exportar.md](exportar.md).
Cada entidade da cena tem componentes e filhos; só as marcadas com `"networked": true` mudam pela rede.
```json
{"networked": true, "components": {
  "Transform": {"position": [0, 6, 0], "rotation": [0, 45, 0], "scale": [3, 3, 3]},
  "Model": {"asset": "cube", "color": "#F5CD30", "texture": "textures/crate.png"},
  "Body": {"motion": "kinematic", "shape": "box"},
  "Spin": {"degreesPerSecond": [0, 60, 0]}}, "children": []}
```
| Componente | Função |
|---|---|
| `Transform` | posição, rotação e escala |
| `Model` | aparência: `cube` ou um `.glb`, com cor, textura e ajuste de lugar |
| `Animation` | animação do `.glb` que está tocando |
| `Gait` | escolhe sozinho entre parado, andando, correndo, no ar e sentado |
| `Pose` | a pose que um script deu pronta, no lugar da animação; veja [animacao.md](animacao.md) |
| `Shapes`, `Tints` | o peso das formas do modelo (morph targets) e a cor de cada parte, dados por um script; idem |
| `Gaze` | vira uma parte do modelo por cima da animação, como a cabeça que acompanha alguém; veja [animacao.md](animacao.md) |
| `Feet`, `Ragdoll`, `Breakable` | pés que acompanham o chão, corpo que cai mole, coisa que se quebra; veja [corpos-e-pedacos.md](corpos-e-pedacos.md) |
| `Attachment` | prende a uma parte de outro modelo, como a mão |
| `Material` | aspereza, metal, luz própria, opacidade e relevo, no lugar dos do modelo; e a textura que corre, como água |
| `Light` | lâmpada para todos os lados ou em facho, com ou sem sombra |
| `Particles` | fogo, fumaça, faíscas, chuva; veja [particulas.md](particulas.md) |
| `Body` | colisão: `static`, `dynamic` (cai e é empurrado) ou `kinematic` (empurra os outros); formas `box`, `sphere`, `cylinder`, `capsule`, `model`, `terrain`, `plants`, `tiles`. Em `model`, `mesh` dá outra malha só para a colisão; `stops` escolhe o que um corpo parado barra: `all`, `bodies` (quem anda; tiros e câmera passam) ou `rays` (só tiros e câmera) |
| `Terrain`, `Grass`, `Plants` | chão com relevo, capim e cópias espalhadas; veja [terreno.md](terreno.md) |
| `Sprite`, `SpriteGait`, `Tiles` | imagens, animação quadro a quadro e mapas de blocos; veja [2d.md](2d.md) |
| `Joint` | liga um corpo a outro ou à cena: dobradiça, trilho, corda; veja [juntas-e-veiculos.md](juntas-e-veiculos.md) |
| `Vehicle`, `Wheel`, `Seat` | carro ou moto, as rodas e os lugares; idem |
| `Script` | comportamento em Luau |
| `Character` | velocidade, pulo e tamanho de um jogador ou de quem anda por conta própria |
| `Spawn` | lugar onde os jogadores aparecem |
| `Part` | outra cena, que só existe com alguém por perto; veja [mundo-por-partes.md](mundo-por-partes.md) |
| `Camera` | só em jogadores: em volta, primeira pessoa, de cima, fixa ou reta |
| `Label` | texto acima da entidade |
| `Sound` | som contínuo vindo da entidade |
| `Video` | vídeo no lugar da textura, com o som vindo dali; veja [videos.md](videos.md) |
| `Spin`, `Slide` | gira; vai e volta |

Um corpo que se move precisa de `"networked": true`.

Componente novo: uma struct com `fields()` e uma linha em `createGameRegistry()`. Com isso ela já é lida da cena, replicada, acessível aos scripts e editável no editor. Nomes amigáveis ficam em `runtime/editor/field_editor.cpp`.

### Luz e materiais
- Cada imagem usa sol com sombra, lâmpadas, luz indireta, reflexos, névoa e brilho em volta do que passa do branco. Sol, céu,
  névoa, exposição e brilho ficam em `settings` da cena, ou em "Ambiente" no editor.
- Até 1024 lâmpadas à vista iluminam; o custo por pixel só conta as próximas.
- As lâmpadas que mais aparecem fazem sombra: 8 para todos os lados na qualidade alta, 4 na média e 2 na baixa. Um facho até
  120° gasta seis vezes menos. As demais atravessam paredes: em lugares fechados, prefira fachos e alcance curto.
- A sombra de uma lâmpada só é redesenhada quando algo se mexe ao alcance dela. `Light.shadow` a desliga; a luminária que é a própria
  entidade não bloqueia a luz.
- `Material.glow` acende o objeto e quase não ilumina os outros: junte com `Light` para uma luminária.
- `Material.opacity` abaixo de 1 é vidro: não faz sombra e é desenhado depois do resto, então use com moderação.
- `Material.flowX` e `flowY` fazem a textura correr sobre a peça: água, esteira, lava, nuvens. São imagens por segundo, para a direita e para baixo da imagem; negativo, para o
  outro lado. Ela se repete ao passar da borda, então precisa emendar consigo mesma. O relevo e o brilho do modelo correm junto; a forma, a colisão e a sombra não mudam. Com 0, para onde
  está. Pela rede só passa a velocidade: a posição pode ser outra na tela de cada um.
- Em um `.glb`, material com `alphaMode` MASK ou BLEND também vai com os vidros, e o alfa da imagem conta: serve para grades, folhas, cabelos e asas. Separe essas faces das cheias, no mesmo modelo.
- A luz que bate nas coisas ilumina as outras, e superfícies lisas refletem o que há em volta; veja [luz-indireta.md](luz-indireta.md).
- Imagens de cor grandes (a partir de 2 milhões de pontos) são comprimidas ao carregar: ocupam um quarto da memória da placa de vídeo.
- Do `.glb` valem cor, aspereza, metal, relevo, transparência (`BLEND`) e luz própria sem textura.

## Módulos
| Pasta | Função | Depende de |
|---|---|---|
| `engine/core` | log, matemática, JSON, bytes, arquivos, passo fixo de simulação | nada |
| `engine/ecs` | entidades e componentes | core |
| `engine/assets` | malhas, esqueletos e modelos glTF binário | core |
| `engine/animation` | poses, misturas e escolha do que tocar, sem cena | core, assets |
| `engine/ragdoll` | divide um esqueleto em partes rígidas e acha quanto cada junta dobra, sem cena nem física | animation, assets |
| `engine/fracture` | parte uma malha em pedaços, sem cena nem física | core, assets |
| `engine/particles` | nascimento e movimento das partículas de uma fonte, sem cena | core |
| `engine/navigation` | por onde dá para andar, busca do caminho e desvio dos outros, sem cena nem física | core |
| `engine/terrain` | relevo, pintura, pincéis, níveis de detalhe e lugar de cada planta, sem cena nem gráficos | core |
| `engine/tiles` | mapas de blocos e as caixas que barram, sem cena nem gráficos | core |
| `engine/scene` | componentes comuns, hierarquia, cenas e objetos reutilizáveis em JSON | core, ecs |
| `engine/streaming` | partes do mundo: onde ficam e como são montadas em outra linha de execução | core, ecs, scene |
| `engine/scene_edit` | cena em edição: desfazer, alças e seleção por raio, sem gráficos | core, ecs, scene |
| `engine/gui` | telas dos jogos: arquivos, valores, arrumação e conferência dos cliques, sem desenhar | core, scene |
| `engine/scene_animation` | anima as entidades e prende umas às partes de outras | animation, scene |
| `engine/scene_particles` | partículas das entidades | particles, scene |
| `engine/scene_terrain` | componentes do terreno e o que há em cada ponto dele | terrain, scene |
| `engine/scene_2d` | componentes 2D, quadro de cada imagem e o bloco em cada ponto | tiles, scene |
| `engine/physics` | colisão, corpos rígidos, juntas, veículos, personagem e raios (Jolt) | core, ecs, assets, scene, scene_terrain, scene_2d |
| `engine/scene_debris` | simula, só para a aparência, os corpos moles e os pedaços | ragdoll, fracture, physics, scene_animation |
| `engine/scene_navigation` | leva os personagens até onde os scripts mandam | navigation, physics, scene |
| `engine/seating` | quem está em cada assento: sentar, dirigir e sair | physics, scene |
| `engine/save` | progresso da partida e de cada jogador, em disco | core |
| `engine/script` | executa os scripts dos jogos (Luau) | core, ecs, scene, scene_terrain, scene_2d, physics, scene_navigation, seating, gui, save |
| `engine/crypto` | cifra, identidades e aperto de mão entre dois lados (Monocypher) | core |
| `engine/network` | UDP, conexões cifradas, mensagens confiáveis ou não, limites contra abuso, busca na rede local | core, crypto |
| `engine/replication` | mantém as entidades iguais em todos os jogadores | core, ecs, scene |
| `engine/platform` | janela, teclado, mouse, controles e imagens (SDL3) | core |
| `engine/input` | ações do jogo ligadas a teclas e botões | core, platform |
| `engine/audio` | efeitos com posição no espaço e música (miniaudio) | core |
| `engine/scene_audio` | música da cena e componentes `Sound` | audio, scene |
| `engine/subtitles` | lê legendas SRT e escolhe o idioma | core |
| `engine/video` | lê e decodifica vídeos AVI em segundo plano, sem mostrar | core, platform |
| `engine/rhi` | interface gráfica abstrata | core |
| `engine/rhi/vulkan` | implementação em Vulkan | rhi |
| `engine/video_player` | um vídeo tocando: a imagem em uma textura e o som junto | video, audio, rhi |
| `engine/scene_video` | os componentes `Video` da cena | video_player, scene |
| `engine/ui` | liga o Dear ImGui à janela e aos gráficos | core, platform, rhi |
| `engine/textures` | comprime imagens para a placa de vídeo | core |
| `engine/renderer` | câmera, malhas instanciadas e com ossos, materiais, sombras do sol e das lâmpadas, partículas, terreno, capim, imagens, mapas de blocos, céu e efeitos de imagem | core, assets, particles, terrain, rhi |
| `engine/gui_view` | desenha as telas dos jogos e recebe mouse, teclado e controle | gui, scene, ui, renderer, platform, video_player |
| `engine/scene_renderer` | desenha as entidades e carrega seus modelos | renderer, scene_animation, scene_particles, scene_terrain, scene_2d, scene_debris, assets, textures, platform |
| `runtime/session` | a partida: servidor oficial, cliente com previsão e regras provisórias | scene, streaming, physics, scene_navigation, seating, script, gui, save, crypto, network, replication |
| `runtime/play` | comandos, câmera, telas e som de um jogador | session, input, scene_audio, scene_video, subtitles, scene_renderer, gui_view |
| `runtime/client` | jogo com janela e gráficos, e a tela inicial | play, scene_renderer, ui |
| `runtime/exporter` | confere um jogo e monta a pasta para distribuir | session, platform, subtitles, video |
| `runtime/editor` | editor visual | play, scene_edit, scene_navigation, scene_renderer, ui, exporter |
| `runtime/server` | servidor dedicado, sem gráficos | session |
| `games/demo` | jogo de demonstração, gerado por `tools/make_demo_assets.mjs` e `tools/make_demo_video.mjs` | |
| `third_party` | bibliotecas externas, com versão e hash fixos | |

## Regras
- `include/` é público; `src/` é privado do módulo.
- A engine não conhece nenhum jogo. Código que só serve a um fica na pasta dele, em `games/`, com um `CMakeLists.txt` próprio.
- Dependências só apontam para baixo e são declaradas em `engine_add_module`.
- Tipos do Vulkan não saem de `engine/rhi/vulkan/src`; os da SDL, de `engine/platform/src` e `vk_surface.cpp`;
  os da Jolt, de `engine/physics/src`; os da miniaudio, de `engine/audio/src`; os do Luau, de `engine/script/src`.
- O ImGui só é usado em `engine/ui`, `engine/gui_view`, `runtime/play`, `runtime/client` e `runtime/editor`.
- No editor, a cena muda só pelas funções de `SceneDocument`: o que não passa por elas não pode ser desfeito.
- API direta do sistema operacional só em `log.cpp`, nos sockets de `engine/network/src`, no sorteio em `engine/crypto/src/random.cpp` e no ícone em `runtime/exporter/src/program.cpp`; no resto, SDL ou biblioteca padrão.
- Dados em arquivo ou rede usam `ByteWriter`/`ByteReader`, nunca cópia de struct: o formato não depende do compilador.
- Caminhos de assets usam `/` e passam por `resolveInside`.
- Nomes de arquivo sempre em minúsculas: o Linux diferencia maiúsculas.
- Animação é só aparência: `session` e `server` não dependem de `animation`, `ragdoll`, `fracture` nem `scene_debris`.
- Structs lidas pelos shaders existem em C++ e em `shaders/frame.slangh`, `scene.slangh` ou no próprio `.slang`: altere sempre as duas.
- `server` e `session` nunca dependem de `platform`, `audio` nem `rhi`.
- Criptografia só com `engine/crypto`: nada de algoritmo próprio, nem `std::random_device` para segredos.
- Mudou o formato de alguma mensagem: aumente `kProtocolVersion`.
- O servidor decide; o cliente só envia comandos. Tudo que chega pela rede é validado.

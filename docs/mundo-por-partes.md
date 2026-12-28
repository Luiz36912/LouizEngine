# Mundo carregado por partes
Um mundo grande é dividido em cenas menores, e cada uma só existe enquanto há alguém por perto. Assim o tamanho do mundo não pesa: contam só as
partes em volta dos jogadores. Vale para um jogador e em rede, com cada pessoa em um lugar diferente. A demonstração tem um mundo de 49
partes: dos quatro portais à esquerda de onde se começa, é o mais à frente.

## Montar no editor
1. Crie uma cena para cada parte, com "Arquivo", "Nova cena...". O ponto 0, 0, 0 dela é o meio do chão da parte.
2. Na cena principal, "Criar", "Parte do mundo", e escolha o arquivo; ou arraste o `.json` de `scenes` para a cena.
3. Em Propriedades, ajuste o tamanho da caixa, que aparece em azul quando a parte está escolhida.

O editor mostra todas as partes nos seus lugares. Para mudar o que há em uma, dê dois cliques nela.

```json
{"components": {"Transform": {"position": [128, 0, 0]},
                "Part": {"scene": "village.json", "size": [128, 80, 128], "distance": 200}}}
```
| Campo | |
|---|---|
| `scene` | a cena, em `scenes/`. A mesma pode estar em vários lugares, também girada |
| `size` | a caixa que ela ocupa, do chão para cima |
| `distance` | existe para quem está a menos que isto da caixa |
| `mode` | `near`: com alguém por perto. `always`: sempre. `never`: nunca; a que estava no mundo sai na hora, sem a espera de 3 segundos de quem só se afastou |
| `remember` | ao voltar, está como ficou; desligado, volta como no arquivo |

- Uma parte não pode ter outras dentro.
- Na cena principal ficam os `settings`, os pontos de partida e o que nunca some, como a saída e quem acompanha os jogadores. Os `settings` e
  os `Spawn` de uma parte só valem ao jogá-la sozinha.
- Use uma névoa (`fogDistance`) perto de `distance`: esconde o momento em que uma parte aparece.
- Terrenos vizinhos precisam da mesma altura na divisa e de quadrados do mesmo tamanho.

## O que acontece com as coisas
- O que saiu do lugar, mudou ou foi destruído continua assim quando a parte volta, até o fim da partida ou a troca de cena. O que os scripts
  guardam em variáveis se perde: eles recomeçam. Use componentes ou `save` (veja [progresso.md](progresso.md)).
- O que um script criou no meio do jogo não é da parte. Personagens e corpos que se movem somem junto com o chão e voltam com ele; o resto fica.
  Quem volta é outra entidade: uma referência guardada por um script deixa de valer (`alive` é `false`); procure de novo com `world.find`.
- Um carro levado para longe mantém a parte de onde veio enquanto houver alguém perto dele.
- Quem é levado de repente para outro lugar encontra as partes de lá já prontas.

## Scripts
```lua
function onPartLoad(part) print(part.name, "apareceu") end -- a entidade que tem o Part; o que há nela já existe
function onPartUnload(part) end                            -- antes de sumir

world.find("Ilha").Part.mode = "always"                    -- "never" fecha uma área; "near" volta ao normal
```
**Cada pessoa com as suas partes:** `world.find("Ilha"):showTo({ana, caio})` deixa a parte só para elas, com o `mode` que ela tiver; `{}` a tira de todos, e
`:showTo()` a devolve. Quem não a tem também não pisa nela nem bate nas paredes dela, então duas partes podem ocupar o mesmo lugar, cada uma com as
suas pessoas. Uma pessoa continua a ver a outra: para ela sumir junto com a sala, use também `ana:showTo(...)`. Corpos soltos não seguem essa regra.

`world.find` só encontra o que existe agora. Para uma tarefa em um lugar distante, deixe a parte em `always` enquanto precisar dela.

## Desempenho
- O arquivo, as formas de colisão, os modelos e as imagens são preparados em outra linha de execução. Na demonstração, a 40 unidades por segundo e
  1000 quadros por segundo, o pior quadro leva cerca de 4 ms.
- Modelos e imagens sem uso há um minuto saem da memória.
- Partes de 64 a 256 unidades servem para a maioria dos jogos. Pequenas demais, entram e saem o tempo todo; grandes demais, trazem coisas que
  ninguém vê.
- Pela rede vai só o que muda nas partes que cada jogador tem: os arquivos todos já têm.

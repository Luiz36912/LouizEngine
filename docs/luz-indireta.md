# Luz indireta e reflexos

A luz que bate em uma coisa ilumina as outras, já com a cor dela, e as superfícies lisas refletem o que há em volta. Não é
preciso preparar nada: vale para qualquer cena, mesmo com objetos, lâmpadas e sol mudando durante o jogo.

## O que muda na cena
- Lugares fechados ficam escuros de verdade: só entra a luz do céu que passa por portas e janelas. Ilumine com `Light`.
- `ambientSky` e `ambientGround`, em `settings`, são a luz de um lugar aberto.
- `indirectLight`, também em `settings` ("Ambiente" no editor), regula a força: 1 é o normal, e 0 volta a dar a mesma luz em todo lugar.
- Quanto menor `Material.roughness`, mais nítido o reflexo. A partir de 0,65, nada aparece com forma. Um espelho é `roughness` 0,03 com
  `metallic` 1.
- Objetos com `Material.glow` iluminam um pouco o que está perto. Para uma luminária, continue juntando `Light`.

## Cenário com a luz já pintada
Um cenário pode trazer a luz na própria textura e aparecer com `Material.glow = 1`. Para quem anda nele fazer sombra, ponha no lugar de cada luminária uma `Light` com:

| Campo | |
|---|---|
| `painted` | acima de 0, a lâmpada não ilumina nada: só tira do cenário a parte da luz dela que está tapada. O número é quanto de luz chega ali por outros lados, na medida de `intensity`: menor = sombra mais escura |
| `size` | raio da luz; a sombra nasce nítida e fica mais macia longe de quem a faz. Vale também para lâmpadas comuns |

- Faz sombra tudo o que não tem `glow`: pessoas, objetos. O cenário, não: a sombra dele já está pintada.
- As que mais contam para quem está em cena têm prioridade: quatro na qualidade alta, duas na média, uma na baixa.

## Limites
- Paredes com menos de 20 cm podem deixar passar um pouco de luz.
- A luz indireta leva alguns segundos para se acertar ao entrar em uma cena ou quando uma luz acende ou apaga, começando pelo que está perto.
- O detalhe da luz indireta diminui com a distância da câmera: a 8 unidades, a 24 e a 72. Depois disso vale a luz do ambiente.
- O reflexo usa o que se vê do lugar da câmera, em todas as direções. O lado de um objeto virado para o espelho e escondido da câmera aparece
  com a cor do lado visível, e o que estiver todo escondido atrás de outra coisa pode faltar.
- Vidros, partículas, capim e imagens 2D não aparecem nos reflexos. Personagens aparecem, mas não mudam a luz indireta.
- Em câmeras retas, as superfícies lisas refletem só o céu e a luz em volta.

## Qualidade
| | Baixa | Média | Alta |
|---|---|---|---|
| Luz indireta | não | sim | sim |
| Reflexos | só o céu | objetos | objetos, com quatro vezes mais definição e bordas suaves |

Na baixa, lugares fechados ficam mais claros que nas outras.

## Por dentro
`engine/renderer/src/light_probes` escolhe os pontos medidos: três grades de 16 x 8 x 16, a cada 1, 3 e 9 unidades, que andam com a câmera.
`surroundings_pass` desenha a cena em volta deles, em imagens de 16 x 16 por lado, até 60 vezes por segundo. Cada ponto guarda a luz que chega e a
distância até as paredes, para a luz não atravessá-las. O panorama dos reflexos sai do mesmo desenho, a partir da câmera, com a
distância de cada pixel. Ele só é feito se houver algo liso à vista, e só o que é liso usa o shader que segue o raio por ele. Versões cada vez menores
do panorama guardam o mais perto e o mais longe de cada pedaço, para o raio pular os espaços vazios sem perder nada fino. Funciona em qualquer placa com Vulkan 1.3, sem traçado de raios por hardware.

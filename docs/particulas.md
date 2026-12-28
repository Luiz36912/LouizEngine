# Partículas

Fogo, fumaça, faíscas, chuva, poeira: muitos pontos que nascem em uma entidade e somem sozinhos.
```json
{"components": {"Transform": {"position": [0, 0.2, 0]}, "Particles": {"rate": 60, "life": 0.9, "speed": 1.6, "spread": 25,
  "area": [0.4, 0, 0.4], "size": 0.55, "endSize": 0.1, "color": "#FFB040", "endColor": "#FF3000", "opacity": 0.6, "glow": 3}}}
```
No editor, **Criar > Partículas** traz fogo, fumaça, faíscas e chuva prontos para ajustar.

| Campo | |
|---|---|
| `rate`, `life` | quantas nascem por segundo; quantos segundos cada uma dura |
| `speed`, `spread` | velocidade para cima da entidade (+Y; negativa, para baixo) e abertura do jato em graus; 360 = para todos os lados |
| `area` | caixa de onde saem, multiplicada pela escala |
| `gravity`, `drag` | m/s² para baixo (negativa sobe) e freio do ar |
| `size`, `color`, `opacity` | ao nascer; `endSize`, `endColor`, `endOpacity`, no fim da vida |
| `glow` | 0 = iluminadas pelo sol e pelas lâmpadas. A partir de 1, somam ao que está atrás, como fogo |
| `stretch` | segundos de movimento que cada uma cobre: vira um risco, como em chuva e faíscas |
| `texture` | PNG ou JPEG no lugar do disco macio |
| `burst`, `times` | quantas saem de uma vez, e quantos jatos já houve |

## Nos scripts
```lua
entity:burst()                 -- solta "burst" partículas de uma vez, para todos
entity.Particles.rate = 0      -- para de soltar; as que já saíram terminam

-- Efeito em um lugar qualquer: já nasce com um jato.
local boom = world.create({Transform = {position = hit.position},
    Particles = {rate = 0, burst = 80, times = 1, speed = 8, spread = 360, drag = 2, glow = 3, color = "#FFD080"}})
wait(1)
boom:destroy()
```
Em uma fonte permanente, quem entra depois na partida vê uma vez o último jato.

## Limites e desempenho
- São só aparência: atravessam paredes e chão, não fazem sombra e não iluminam. Para uma fogueira, junte uma `Light`.
- Cada computador sorteia as suas: não gastam rede, mas não são idênticas entre os jogadores.
- Até 20 mil por fonte. O número custa pouco; pesa mais o tamanho na tela. Fumaça grande e perto da câmera é o caso mais caro.
- Com a qualidade alta, somem aos poucos ao encostar no chão e nas paredes; nas outras, o corte aparece.

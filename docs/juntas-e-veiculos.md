# Juntas e veículos

## Juntas
`Joint` liga um corpo `dynamic` a outro corpo ou a um ponto fixo da cena. A posição em que os dois estão quando a junta
surge é o zero dela.

| `type` | Serve para |
|---|---|
| `hinge` | girar em um eixo: porta, gangorra, ponte levadiça |
| `slider` | deslizar em um eixo: gaveta, portão |
| `ball` | girar para todos os lados em torno de um ponto: corrente, reboque |
| `rope` | manter dois pontos a no máximo `max` de distância; a corda é desenhada |
| `fixed` | colar um corpo no outro, até `breakForce` |

```json
{"networked": true, "components": {
  "Transform": {"position": [0, 1.25, 0], "scale": [1.2, 2.4, 0.1]},
  "Model": {}, "Body": {"motion": "dynamic", "mass": 20},
  "Joint": {"type": "hinge", "anchor": [-0.5, 0, 0], "axis": [0, 1, 0], "min": -100, "max": 100}}}
```
- `anchor`: o ponto da junta, em relação à entidade e multiplicado pela escala dela. `other`: nome do outro corpo; vazio = a cena.
- `min` e `max`: limites, em graus ou unidades; iguais = livre. Em `ball`, `max` é quanto ela se afasta de `axis`, e `twist`, quanto gira em torno dele. `spring` os torna elásticos.
- `motor`: `speed` mantém a velocidade `goal`; `position` vai até `goal`. `force` limita a força. Uma porta com mola é um motor
  `position` com `goal` 0 e força pequena.
- Vários pontos no mesmo corpo: uma junta em cada filho. O balanço da demonstração tem quatro cordas assim.
- Na corda, `otherAnchor` é a outra ponta: em relação ao outro corpo ou, sem ele, à cena.

Nos scripts:
```lua
trailer:join(car, {type = "ball", anchor = vector.create(0, 0, -1.6)})
entity:join(nil, {type = "rope", max = 5, otherAnchor = vector.create(0, 10, 0)}) -- presa à cena
door.Joint.goal = 90             -- com motor "position", abre
print(door.jointPosition)        -- graus ou unidades; nil se a junta não tiver um eixo
entity.Joint = nil               -- solta
function onJointBreak() end      -- a força passou de breakForce
```

## Veículos
Um corpo `dynamic` com `Vehicle` e, dentro dele, uma entidade para cada roda (`Wheel`) e cada lugar (`Seat`). A frente é -Z. No
editor, "Criar", "Carro" monta um de blocos.

- `Wheel`: o `Transform` é o centro da roda com o veículo parado, e o eixo dela é X. `steer`: até quantos graus vira; `drive`: tem
  tração. Ela gira, vira e acompanha o chão sozinha na imagem. Até 12 por veículo.
- `Vehicle.balance`: centro de massa; mais baixo tomba menos. `maxTilt`: até quantos graus inclina. `leans`: motos, que se inclinam
  nas curvas.
- `Seat`: `driver` dirige; `reach` é a distância de onde se entra; `exit`, onde a pessoa fica ao sair. Se não couber ali, a engine
  procura outro lado. Um `Seat` fora de um veículo é um banco comum.

### Comandos
Em `input.json`, a ação `use` entra e sai e `handbrake` é o freio de mão. O direcional `drive` dirige; sem ele, vale `move`.
```json
"actions": {"use": ["E", "PadEast"], "handbrake": ["Space", "PadSouth"]},
"sticks": {"drive": {"up": ["W"], "down": ["S"], "left": ["A"], "right": ["D"], "pad": "left", "triggers": true}}
```
`triggers`: no controle, o gatilho direito acelera e o esquerdo freia e dá ré. Quem entra por qualquer lado vai para o volante,
se ele estiver livre. Sem ninguém no volante, o veículo fica freado.

### Scripts
| | |
|---|---|
| `person:sit(car)` | senta em um assento, ou no primeiro livre de um veículo; `false` se não houver |
| `person:standUp()` | sai |
| `person.vehicle` | o veículo ou assento em que está, ou `nil` |
| `car.driver` | quem dirige, ou `nil` |
| `car:drive(gas, steer, handbrake)` | dirige sem ninguém: -1 a 1, vale até a próxima chamada; sem nada, estaciona |
| `onSit(person, seat)`, `onStandUp(person, seat)` | no script do veículo ou do assento |

`entity.Sound.pitch` muda o tom aos poucos: veja o motor em `games/demo/scripts/car.luau`.

## Em rede
O servidor simula os veículos. No computador de quem dirige, o carro responde na hora e é corrigido sem saltos; os outros o
veem com um pequeno atraso. Batidas em objetos leves e em outros carros são decididas pelo servidor, por isso aparecem depois do
tempo de resposta da rede. Pessoas não seguram o carro: são tiradas da frente, sem se machucar. Para dano, use `onTouch`.

A animação de quem está sentado é `Gait.sit` (padrão `Sit`).

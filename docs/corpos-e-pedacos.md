# Corpos que caem e coisas que se quebram

O tombo, os pedaços e o ajuste dos pés são só aparência: cada computador calcula os seus, sem gastar rede. O servidor só diz
quem caiu e o que se quebrou. Por isso os pedaços não barram ninguém e podem parar em lugares um pouco diferentes para cada jogador.

## Pés no chão
`"Feet": {}` em quem usa `Gait`: parado ou andando, cada pé acompanha o que está embaixo dele.
- `left` e `right`: as partes do modelo que são os pés (`FootL` e `FootR`). A perna são as duas de que cada pé depende.
- `reach`: quanto um pé pode subir ou descer.

## Corpo mole
```lua
function onTouch(other, place, speed)
    if speed < 6 then return end
    entity.Ragdoll = {push = other.velocity, part = "Spine"} -- cai
    wait(5)
    entity.Ragdoll = nil -- volta à animação
end
```
- `push`: empurrão, em unidades por segundo. `part`: a parte que o recebe; sem ela, o corpo todo. `stiffness`: 0 mole, 1 quase duro.
- Serve para qualquer `.glb` com esqueleto. O tamanho de cada parte vem da malha, e quanto cada junta dobra, das animações: um
  modelo sem nenhuma animação cai com limites genéricos.
- Quem tem `Ragdoll` não anda, não barra e não é atingido. A entidade continua onde estava, e o corpo se levanta ali: para ele se
  levantar em outro lugar, mude `entity.position` antes.

## Quebrar
```json
{"networked": true, "components": {"Transform": {"scale": [2, 2.5, 0.1]}, "Model": {}, "Body": {},
  "Breakable": {"speed": 5, "pieces": 24, "inside": "#D8F4FF", "sound": "sounds/break.wav"}}}
```
- `speed`: a batida que quebra, em unidades por segundo; 0 = só os scripts quebram. `seconds`: quando os pedaços somem.
- `entity:shatter(point, force)` quebra na hora, com ou sem `Breakable`; os dois valores podem faltar. Precisa de `Model` e de `networked`.
- `onShatter()` é chamada no script da entidade antes de ela sair da cena, com tudo o que está dentro dela.
- Modelos com esqueleto não se quebram. Os fechados (sem buracos na malha) ficam melhores: o corte aparece cheio, na cor `inside`.

## Desempenho
Sem nada caído ou quebrado, o custo é nulo; parados no chão, os corpos custam quase nada. Ficam no máximo 600 pedaços: os
mais antigos somem primeiro. Os pedaços são calculados quando a coisa aparece na cena: prefira tamanhos repetidos, que são
calculados uma vez só, e até uns 30 pedaços por coisa.

# Progresso

Scripts guardam valores que continuam existindo na próxima partida.
```lua
local coins = save.get("coins", player) or 0   -- nil se nunca foi guardado
save.set("coins", coins + 1, player)           -- nil apaga
save.set("phase", 3)                           -- sem jogador: da partida
save.clear(player)                             -- começar de novo; sem jogador, limpa o da partida
```
- **Valores:** números, textos, `true`/`false`, `vector`, listas e tabelas com chaves de texto. Entidades não: guarde nome,
  posição ou o que permita recriá-las.
- **Vários jogos salvos:** use uma tabela por vaga, como `save.set("slot1", {phase = 3, coins = 20}, player)`.
- **Formato novo:** guarde também um número de versão e, ao ler, converta o que for antigo.
- Até 4 MB por jogador e 4 MB por partida.

## Quando e onde
Não é preciso mandar gravar: o que mudou vai para o disco em até 5 segundos, quando alguém sai e ao fechar. `onPlayerLeave`
ainda pode usar `save.set`. A troca do arquivo é feita de uma vez e a versão anterior fica em `.bak`: uma queda de energia
perde no máximo os últimos segundos. Um arquivo danificado é guardado como `.broken`.

O progresso fica com quem hospeda a partida:

| | Pasta |
|---|---|
| `client`, sozinho ou com `--host` | Windows: `%APPDATA%\id\save`; Linux: `~/.local/share/id/save` |
| `server` | `saves/id`, ao lado do programa |
| teste no editor | não grava |

`id` vem de `game.json` (`"id": "demo"`). Não mude depois de publicar: o progresso ficaria na pasta antiga. `--saves PASTA`
escolhe outro lugar e `--no-save` desliga.

## Quem é quem
Na primeira vez, o jogo cria `player.key` na pasta da pessoa; é por ela que um servidor a reconhece. Não a envie a ninguém. Quem trocar de
computador precisa levar esse arquivo. Duas janelas no mesmo computador têm progressos separados.

O arquivo nunca é enviado: veja [online.md](online.md).

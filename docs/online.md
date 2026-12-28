# Jogar em rede com segurança

A conexão é sempre cifrada, na internet e na rede local, sem nada para configurar.

## Abrir um servidor
```
server --password abre-te --players 16
```
| | |
|---|---|
| `--password TEXTO` | só entra quem souber; use uma senha longa. No jogo, "Abrir partida para outros" também pede |
| `--per-address N` | jogadores por endereço de internet, padrão 8; aumente se muitos jogam da mesma casa ou escola |
| `--hidden` | não aparece na busca da rede local |

Pela internet, libere e redirecione a porta UDP 27600 para o computador do servidor.

## Abrir e entrar pelas telas do jogo
Um jogo não precisa da tela inicial da engine: um botão dele abre a partida, e outro entra na de alguém. Estes cliques não passam pelos scripts, e a
senha não sai do computador.

```json
{"modal": true, "back": "close", "elements": [{"anchor": "center", "gap": 10, "children": [
  {"type": "button", "text": "Abrir para outros", "click": "@host arena.json"},
  {"items": "@matches", "type": "button", "text": "{name}, {players} jogando", "click": "@join {address}"},
  {"type": "input", "name": "address", "text": "endereço", "maxLength": 120, "value": "{@match.tried}", "click": "@join"},
  {"type": "input", "name": "password", "text": "senha, se houver"},
  {"type": "text", "text": "Não deu certo: {@match.problem}", "visible": "{@match.problem}"}
]}]}
```

| Em `click` | |
|---|---|
| `@host`, `@host cena.json` | recomeça com a partida aberta para outros, na cena de sempre ou nesta. A senha é o que estiver no campo `password` da tela |
| `@join`, `@join endereço` | entra nesta partida; sem endereço, na do campo `address` |
| `@trust endereço` | o mesmo, aceitando que o servidor não é mais o de antes |
| `@leave` | sai da partida e recomeça sozinho |

| Valor | |
|---|---|
| `{@match.kind}` | `alone`, `host` ou `guest` |
| `{@match.address}` | em `host`: o endereço deste computador na rede local, para dizer a quem vai entrar |
| `{@match.problem}` | por que a partida pedida acabou ou não começou; o jogo recomeça sozinho, e a tela pode mostrar isto |
| `{@match.changed}` | verdadeiro se foi porque o servidor não é mais o mesmo: ofereça `@trust` |
| `{@match.tried}` | o último endereço |
| `@matches` | em `items`: as partidas abertas na rede local, com `name`, `players` e `address`. O jogo procura enquanto uma tela aberta mostrar a lista |

Nos scripts, `world.online()` diz se a partida está aberta. `"maxPlayers"`, em `game.json`, limita quantos cabem, com quem a abriu (padrão 16). Quem entra
precisa ter a mesma pasta do jogo. Um computador que ainda carrega tem 30 segundos antes de ser dado como perdido.

## Conferir se o servidor é o verdadeiro
Ao abrir, o servidor mostra um código. Divulgue o endereço junto com ele, como `jogo.com:27600#0d66c6a6...`: quem entrar assim só
conecta se for o servidor certo. Sem o código, o jogo guarda o do primeiro acesso e recusa se ele mudar; a pessoa pode aceitar a
troca. Essa memória vale para a internet. Na rede local os endereços mudam de dono, então só o código escrito protege.

O código vem de `server.key`, na pasta de progresso (`--saves`). Faça cópia desse arquivo e não o divulgue: com ele, outra pessoa
se passa pelo servidor. Sem a pasta (`--no-save`), o código muda a cada vez.

## Banir
A cada entrada, o servidor mostra o endereço e o código da pessoa. Crie `banned.txt` na pasta de progresso, com um por linha:
```
4ed00dd03a7158756e496f7725b7dc64   # xingou no chat
203.0.113.7
```
Vale em um segundo, inclusive para quem está jogando. Um código novo é fácil de criar; para insistentes, use o endereço.

## O que está protegido
- **Conversa:** ninguém no caminho lê, altera ou repete o que passa. Uma chave nova é criada a cada conexão.
- **Identidade:** `player.key` nunca sai do computador. Nem quem opera um servidor consegue entrar em outro no lugar da pessoa.
- **Servidor:** pacotes com endereço falso não ocupam memória; entradas, tentativas de senha e mensagens têm limite; quem conecta
  e não joga perde a vaga em 30 segundos.
- **Regras do jogo:** o servidor decide tudo e confere cada comando.

## O que não está
- Um ataque que lote a própria internet do servidor só é contido por quem fornece a hospedagem.
- Um jogo adulterado ainda pode mostrar o que recebe, como a posição de quem está atrás de uma parede, ou jogar por alguém (*bot*).
- Confie nos scripts só no que o servidor calcula: `player.eye` e `player.pointer` vêm do jogador.

A cifra é da [Monocypher](https://monocypher.org), e o aperto de mão segue o padrão
[Noise](https://noiseprotocol.org) (`Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b`). O conjunto não passou por auditoria externa.

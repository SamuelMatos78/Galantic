# API e submissão

## O que o HAR realmente contém

**CONFIRMADO.** `dataEternal/eternagame.org.har` tem 46 entradas; todas são `GET` bem-sucedidas de JavaScript estático (a página Eterna principal e bundles). Não há chamada observada a `/get/`, `/post/`, `post_solution`, puzzle JSON ou submissão. O resumo foi feito sem expor cookies, tokens ou valores pessoais do HAR. Portanto, endpoints e payloads abaixo são **CONFIRMADOS no código cliente capturado**, mas **não observados como tráfego no HAR**.

## Chamada exata de puzzle

**CONFIRMADO no código, não observado no HAR.** Em `dataEternal/eterna-javascript.json`, `files[17]`, bundle `main.cec8f11d0604bd505198.js`, `GameClient.getPuzzle(e,n)` executa conceitualmente:

```text
this.get("/get/", {type: "puzzle", nid: e, script: n}).then(response => response.json())
```

`GameClient.get` cria `new URL(path, this.baseURL)`, anexa parâmetros em `URL.searchParams`, faz GET com `Content-Type: text/plain` e `credentials: include`. O bundle define `sv.SERVER_URL=window.location.origin` e passa esse valor a `GameClient`. Para a página capturada em `https://eternagame.org`, o URL efetivo padrão é `GET https://eternagame.org/get/?type=puzzle&nid=<id>&script=-1`; `PuzzleManager.getPuzzleByID(id, script)` usa `script=-1` quando o segundo argumento não foi informado. Se a aplicação passa outro script, esse valor é repassado. A ordem de parâmetros pode variar.

O consumidor lê `response.data.puzzle`; `response.data` também pode carregar `hairpins` e `cleared`. O campo `objective` do puzzle é interpretado pelo cliente como uma string JSON. Não há corpo de request. A URL efetiva é derivada de `window.location.origin` (definido em `sv.SERVER_URL`), não de um host codificado em `getPuzzle`. O HAR não registra essa chamada e não há payload real nesta pasta. O processo de captura autorizada está em [CAPTURA.md](CAPTURA.md).

## Rotas do GameClient

Recurso de origem: `dataEternal/eterna-javascript.json`, `files[17]`, `main.cec8f11d0604bd505198.js`. A classe minificada `p3` preserva estes métodos:

| Método | Endpoint e parâmetros observáveis | Resultado esperado no cliente | Status |
|---|---|---|---|
| `getPuzzle(id, script)` | `GET /get/?type=puzzle&nid={id}&script={script}` (`script` é opcional/possivelmente `-1`). | JSON; `PuzzleManager.getPuzzleByID` lê `response.data.puzzle`, além de `cleared`/hairpins se fornecidos. | **CONFIRMADO no código**, ausente do HAR. |
| `submitSolution(data)` | `POST /post/`; `GameClient.submitSolution` acrescenta `type=post_solution`. | JSON; o chamador lê `response.data`, `new_achievements`, `data.error` e opcionalmente `data["solution-id"]`. | **CONFIRMADO no código**, ausente do HAR. |
| `getPuzzleVotes(id, round)` | `GET /get/?type=votes&puznid={id}&round={round}`. | JSON com votos processados pelo navegador de soluções. | **CONFIRMADO no código**, fora do fluxo mínimo. |
| `getSolutions(id, limit, skip)` | `GET /get/?type=solutions&puznid={id}&limit={limit}&skip={skip}`. | Lista de soluções. | **CONFIRMADO no código**, fora do fluxo mínimo. |
| `getSolutionInfo(id)` | `GET /get/?type=solution_info&solid={id}&round=1`. | JSON de uma solução; pode conter `fold-data`. | **CONFIRMADO no código**, fora do fluxo mínimo. |

A rota-base do cliente legado também aparece em `files[9]`, `eterna-application.js`: `GET_URI="/get/"` e `POST_URI="/post/"`. `files[13]`, `presenter.js`, confirma o padrão legado de `type=...` no query/form. Esse arquivo não é evidência de chamadas no HAR.

## Formato de envio

`PoseEditor.createSubmitData(title/comment, undoBlock)` constrói os dados que `submitSolution` envia:

- comuns: `title`, `body` (comentário), `puznid`, `sequence`, `energy`, `repetition`, `gu`, `gc`, `ua`, `move-history`, `annotations`;
- para puzzle comum: `pointsrank=true` e `next-puzzle` ou `recommend-puzzle` conforme configuração;
- para Experimental: `ancestor-id` se houver, `melt`, `fold-data` (JSON serializado com undo blocks) e `selected-nts`.

Os valores de estrutura como `annotations`, `move-history` e `fold-data` são serializados para strings. `sequence` é a sequência transformada para o estado de submissão. O cliente define `energy` como o valor de energia livre local dividido por 100. `GameClient.post` monta `FormData` e chama `fetch` com `method:"POST"` e `credentials:"include"`; o cliente não define um `Content-Type` manual para esse POST.

## Autenticação e identidade

**CONFIRMADO no bundle.** `GameClient.get` usa `credentials:"include"`; logo o fluxo normal usa a sessão de mesmo domínio. `authenticate()` consulta `/eterna_authenticate.php` e interpreta o retorno de texto como usuário/ID ou “NOT LOGGED IN”. `login()` envia um formulário para `/login/` e depois chama `refreshCsrfToken()`. O token é obtido de `GET /get/csrf-token` e exposto pelas propriedades `csrfToken` e `csrfHostname`.

`submitCurrentPose` exige `sv.playerID` no fluxo comum e apresenta prompt para login caso esteja ausente. O identificador do usuário não aparece como campo explícito no payload comum; a associação ao perfil depende da sessão autenticada que acompanha o POST.

**DESCONHECIDO.** O método `post()` capturado não mostra um campo ou header CSRF explícito, apesar de o cliente carregar/expor o token. Não inferir ausência de proteção: mecanismo adicional por cookie, wrapper ou configuração do servidor pode existir. O HAR não contém request de escrita para verificar isso.

## Confirmação, IDs e limites

**CONFIRMADO no código.** O cliente espera JSON. Após o POST, `submitSolution` considera `response.data.error` como falha; se não há `error`, registra sucesso e usa `data["solution-id"]` como ID ancestral, quando presente. A resposta pode incluir `new_achievements`. O painel de missão comum recebe `data`; Experimental não é exibido como “missão resolvida” pelo mesmo fluxo.

**DESCONHECIDO.** Não há exemplos de respostas do servidor, confirmação HTTP real, IDs retornados, limite de frequência ou algoritmo de rate limit no HAR. `num-submissions` aparece como vagas de soluções por rodada na interface; não foi observado como limite de chamadas POST.

## É possível submeter de um programa C sem abrir navegador?

**CONFIRMADO tecnicamente, com limites:** o bundle usa endpoints HTTP de mesmo domínio, envio `multipart/form-data` via `FormData` e cookie de sessão (`credentials: include`). Um cliente local poderia reproduzir um POST somente se tivesse uma sessão autenticada válida e atendesse aos controles do servidor.

**DESCONHECIDO quanto a autorização/suporte:** os arquivos não documentam uma API pública para automação, fluxo de login de máquina, contrato de CSRF nem autorização para terceiros chamarem diretamente essa API interna. Assim, a captura **não comprova** um mecanismo standalone permitido. Não use nem reproduza credenciais do HAR. O caminho permitido precisa ser confirmado com a plataforma ou por documentação oficial; não houve requisição real nesta investigação.

## Fase 2 — política operacional

Nenhum cliente de escrita ou submissão foi implementado. Não se fizeram requests ao Eterna nesta fase. O validador C trabalha somente sobre JSON local; captura e referência manual estão descritas em [CAPTURA.md](CAPTURA.md) e [PARIDADE.md](PARIDADE.md).

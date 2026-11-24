# Captura legítima de `data.puzzle`

## Procedimento no navegador

1. Abra o puzzle normalmente no site, na sua própria sessão autorizada.
2. Abra as ferramentas de desenvolvedor (`F12`) e selecione **Network/Rede**.
3. Ative **Preserve log/Preservar registro**, filtre por **Fetch/XHR** e recarregue a página do puzzle.
4. Localize a requisição `GET` cujo query string contém `type=puzzle` e o `nid` do puzzle. O bundle examinado constrói `/get/` sobre `window.location.origin`; para a origem capturada, espere `https://eternagame.org/get/?type=puzzle&nid=...&script=-1` no caminho padrão.
5. Na aba **Response/Resposta**, copie apenas o corpo JSON para um arquivo local. Preserve o envelope, se houver (`data.puzzle`), pois o parser desta fase aceita tanto esse envelope quanto o objeto puzzle isolado.
6. Verifique localmente que o arquivo contém o puzzle certo e mantenha-o fora de repositórios/compartilhamentos públicos até remover campos pessoais desnecessários. Nunca copie/exporte headers, cookies, `Authorization`, tokens CSRF, armazenamento local ou a sessão.

Não use **Copy as cURL**, não exporte o HAR autenticado e não publique a aba **Headers**. A captura da resposta não exige compartilhar credenciais. O HAR que já está neste diretório não contém essa resposta: suas 46 entradas são downloads GET de recursos estáticos.

## Campos a preservar no fixture local

Para reproduzir o parser e as verificações desta fase, preserve `id`, `type`, `secstruct`, `objective`, `beginseq`, `locks`, `constraints`, `folder`, `usetails` e `check_hairpin` exatamente como retornados. `objective` no bundle é uma string contendo JSON. Não remova campos de `objective` se o alvo tiver propriedades especiais; em vez disso, anote a feature como não suportada até ela ser implementada.

Não é necessário conservar `username`, comentários ou identificadores de conta para a avaliação local. Se o arquivo for compartilhado, remova também esses campos e qualquer material pessoal da descrição, sem alterar os campos que definem o puzzle.

## Fluxo confirmado no código capturado

`dataEternal/eterna-javascript.json`, `files[17]` (`main.cec8f11d0604bd505198.js`): `GameClient.getPuzzle(e,n)` chama `this.get(t.GET_URI,{type:"puzzle",nid:e,script:n})`, e `GET_URI` vale `/get/`. `GameClient.get` usa `URL.searchParams.append`, faz `fetch` GET com `credentials:"include"` e retorna a resposta HTTP para `.json()`. `sv.SERVER_URL` é `window.location.origin`, passado ao construtor do cliente. `PuzzleManager.getPuzzleByID` usa `script=-1` se o argumento não foi informado e lê `response.data.puzzle` antes de chamar `parsePuzzle`.

Assim, para a origem da página capturada o URL padrão é `https://eternagame.org/get/?type=puzzle&nid=<id>&script=-1`. O HAR presente não confirma nenhum request a essa rota; apenas o código do cliente confirma a composição do URL. Confirme o request já realizado pela própria página na aba Network, sem emitir requisições nesta análise.

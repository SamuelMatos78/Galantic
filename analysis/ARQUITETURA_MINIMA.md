# Arquitetura mínima e mapa dos scripts

> Registro histórico da exploração/PoC. O fixture real e ViennaRNA foram disponibilizados posteriormente. O núcleo atual, fábrica persistente, testes e resultados estão em [MOTOR_ESTRUTURAL.md](MOTOR_ESTRUTURAL.md) e [BIBLIOTECA_GLB.md](BIBLIOTECA_GLB.md); as limitações descritas abaixo referem-se ao protótipo preservado.

## Resultado da inspeção

`eterna-local/` contém 19 arquivos JavaScript. A captura fonte `dataEternal/eterna-javascript.json` contém 41 corpos JS: os mesmos 19 mais 22 chunks carregados pelo app. O HAR registra 46 respostas estáticas JavaScript, incluindo a página `/puzzles/11098074/play`, mas não registra `GET /get/?type=puzzle...` nem corpo JSON de puzzle. Não há fixture real de `11098074` no repositório.

O campo de dados do puzzle é obtido pelo próprio cliente via `GameClient.getPuzzle(id, script)`; o parser lê `response.data.puzzle`. Essa interface de leitura não exige cliques. A captura atual, porém, não contém a resposta. O acesso de rede desta execução falhou em DNS (`Could not resolve host: eternagame.org`), então o solver ainda não foi rodado no puzzle real.

## Mapa dos 19 scripts em `eterna-local/`

Os índices correspondem a `files[0..18]` de `dataEternal/eterna-javascript.json`.

| Arquivo | Papel observado |
|---|---|
| `frontend/jscripts/jquery/jquery-1.7.2.min.js` | jQuery legado, dependência da interface antiga. Cabeçalho identifica a licença do jQuery. |
| `frontend/jscripts/jquery/jquery-unselectable.js` | Helper de interação/seleção da interface antiga. |
| `frontend/jscripts/jquery-ui/jquery-ui-1.8.7.custom.min.js` | Widgets da interface antiga; cabeçalho declara MIT ou GPL v2. |
| `frontend/jscripts/json/json2.js` | Compatibilidade JSON para navegadores antigos. |
| `frontend/jscripts/application.js` | Inicialização da aplicação legada. |
| `frontend/jscripts/utils.js` | Helpers comuns da interface antiga. |
| `frontend/jscripts/ajaxmanager.js` | Transporte AJAX da interface antiga. |
| `frontend/jscripts/datamanager.js` | Estado/stash da interface antiga. |
| `frontend/jscripts/usermanager.js` | Estado de usuário/autenticação da interface antiga. |
| `frontend/jscripts/eterna/eterna-application.js` | Define `/get/`, `/post/` e configuração global legada. |
| `frontend/jscripts/eterna/eterna-utils.js` | Desenho e utilitários de estruturas e sequências. |
| `frontend/jscripts/eterna/script-library.js` | API antiga de scripts: `Library.fold(seq)` e `energyOfStruct(seq, structure)` delegam ao applet `#maingame` ou ao Flash `/eterna_resources/scriptfold.swf`. Também contém `nextSequence*` e geradores aleatórios. O SWF não está capturado. |
| `frontend/jscripts/eterna/script-interface.js` | Interface de scripts, incluindo `ScriptInterface.eval` e funções de entrada/saída. |
| `frontend/jscripts/eterna/presenter.js` | Presenter legado: fluxo da página, puzzles e chamadas de transporte. |
| `0.b0f5d7ccd6c561cbc156.js` | Chunk webpack de recursos/estado gráfico; não contém o motor de folding. |
| `344.dc7227b46fbb576763d6.js` | Chunk de runtime/polyfills e dependências de renderização. |
| `353.4eceaac24a8a032fc81f.js` | Dependências grandes de renderização/modelos ONNX; não é por si só o folder de RNA. |
| `main.cec8f11d0604bd505198.js` | Aplicação atual: `PuzzleManager.getPuzzleByID`, `parsePuzzle`, modelo `Puzzle`, constraints, seleção de folder, wrappers de folding e protocolo de workers. |
| `vendor.2e0627362fc0871cbaaa.js` | Dependências de runtime/UI. O banner aponta para `vendor...LICENSE.txt`, ausente da extração. |

Os bundles com source map terminam em `sourceMappingURL`, mas os `.map` não foram extraídos. `main` também aponta para `main...LICENSE.txt`, igualmente ausente.

## Folding: dependências e interface de cálculo

`main.cec8f11d0604bd505198.js` não é um motor isolado. O wrapper interno `EternaFold` expõe `foldSequence`, `scoreStructures` e `getDotPlot`; seu `create()` carrega os chunks webpack 131 e 778 e passa o módulo compilado por `IO.loadProgram`. `DEFAULT_TEMPERATURE` vale 37 °C; o wrapper EternaFold usa `gamma=0.7` por padrão e `EternaFoldThreshknot` tem o caminho de pseudonó. `Vienna2` chama diretamente `GetDotPlot` e `FullEval` no módulo carregado e retorna energia e nós da estrutura. Esses métodos são interfaces internas do app, não um contrato standalone estável.

Há ainda workers. O cliente de Ribotree cria `new Worker(...)`, envia `solve` com parâmetros de MCTS (`iterations`, `stride`, `numChildren`, `explorationConstant`) e trata mensagens `mfe_request`/`bpps_request`. Um worker em si não equivale ao folder: solicita ao thread principal resultados MFE e de probabilidades.

Os outros 22 corpos JS da captura confirmam dependências adicionais, mas não estão em `eterna-local/`: `43ab11f2cd7bb9029561.js` (chunk 131) contém glue Emscripten e caminhos de fonte EternaFold; `09219327c85e13d3d58c.js` (992) contém Vienna2 e referência a `vienna2.wasm`; `96c087a54db4f68b7e3d.js` (432) contém Vienna; chunks adicionais incluem ContraFold, NuPACK e LinearFold C/E/V. O bundle também configura `ort-wasm*.wasm` e uma sessão ONNX para o caminho RibonanzaNet. Os corpos WASM, pesos ONNX e `scriptfold.swf` não aparecem entre os 41 recursos JS capturados. Portanto, os 19 arquivos não bastam para executar esses motores offline.

O README upstream do EternaJS confirma que os modelos são dependências separadas, omitidas por restrições de licença/disponibilidade, e que o projeto usa versões e patches próprios: Vienna 1.8.5, Vienna 2.1.8 modificada para comportamento equivalente a 2.1.9, além de outros motores. O código chama esses folders diretamente; não é necessário simular cliques para calcular quando a implementação e os artefatos do motor estão disponíveis. Referência: [README de build dos folders do EternaJS](https://github.com/eternagame/EternaJS/blob/dev/lib/README.md).

## Arquitetura executável implementada

Foi adicionado `src/eterna_solve.c` como primeiro ciclo C orientado por restrições:

1. **Decomposição:** converte dot-bracket simples em vetor de pares, stems, hairpins, loops internos, multiloops e posições não pareadas.
2. **Biblioteca compacta:** seis pares `AU/UA/GC/CG/GU/UG`, com ordenação heurística `GC > AU > GU`. Não usa banco de motivos externo.
3. **Montador:** parte de `beginseq` (ou `A` se ausente), mantém `locks`, escolhe domínios de pares que satisfazem a estrutura e minimizam mutações; mantém bases iniciais em lacunas não pareadas.
4. **Propagação:** remove opções incompatíveis com bases fixas e propaga `MUTATION`/`MINMUTATION` antes da dobra. Reporta decisões e opções eliminadas.
5. **Validação física:** chama o executável nativo ViennaRNA `RNAfold` diretamente (`RNAfold --noPS --dangles=2 --temp=37`). Se o folder retorna conflito, tenta mudanças locais apenas em pares-alvo incorretos e posições não pareadas envolvidas em pares fora do alvo. Limita chamadas por `--max-folds`.
6. **Registro:** emite JSON com tempo, tentativa e chamada bem-sucedida ao motor, restrições eliminatórias, cobertura da tabela de pares, conflitos, F1 estrutural, energia e estado local. Sempre registra `eterna_server_validation: NOT_CHECKED` e `submission: DISABLED`.

O adaptador atual usa o CLI nativo de ViennaRNA em processo separado porque RNAlib/RNAfold não estão instalados neste ambiente. A comparação estrutural usa pares por posição; F1 é `2TP/(2TP+FP+FN)`. O relatório nunca rotula um resultado local como aceitação do Eterna.

## Build, execução e evidência disponível

Dependências de build: compilador C11 e `json-c`. Para dobrar, instale ViennaRNA e torne `RNAfold` acessível no `PATH` ou defina `RNAFOLD_BIN`.

```sh
make
./build/eterna-solve PUZZLE.json --max-folds 64 --out report.json
./build/eterna-solve PUZZLE.json --no-fold
./build/eterna-validate fixtures/synthetic_basic.json GUAAAUAC
```

Verificação executada nesta máquina: `make clean all` compila sem warnings. No fixture sintético, `--no-fold` constrói `GAAAAAUC` (1 mutação), mantém as duas travas, satisfaz `MUTATION,3`, decompõe 1 stem/1 hairpin e elimina 5 das 12 escolhas de pares pelas travas. Com `MUTATION,1`, a propagação elimina outras 4 opções; com `MINMUTATION,2,MUTATION,2`, constrói `GGAAAACC` com 2 mutações. O harness antigo retorna `PASS_HARNESS_ONLY` em seu próprio fixture sintético. Execução com `--max-folds 1` tentou iniciar RNAfold, mas o binário não existe: zero chamadas bem-sucedidas ao motor, uma tentativa, status `ENGINE_UNAVAILABLE_OR_FAILED`. O código não recebeu dados reais do puzzle, portanto estas são medições do harness sintético, não evidência real do Eterna.

## Licenças e limites de reutilização

O EternaJS upstream publica uma licença proprietária para pesquisa interna não comercial: proíbe redistribuição/transferência e reserva os direitos não concedidos; entidades comerciais devem pedir licença. O README de build diz explicitamente para conferir a licença e disponibilidade dos motores. Assim, a extração local não foi incorporada ao solver. Consulte [LICENSE do EternaJS](https://github.com/eternagame/EternaJS/blob/dev/LICENSE) e [instruções de folding](https://github.com/eternagame/EternaJS/blob/dev/lib/README.md). A licença oficial upstream pode não identificar a revisão exata dos bundles capturados.

ViennaRNA publica termos próprios: permitem pesquisa, ensino, uso comercial e modificação com atribuição; redistribuição não pode cobrar taxa além de mídia e inclusão em produto comercial requer contato com os autores. Ver [COPYING oficial](https://github.com/ViennaRNA/ViennaRNA/blob/master/COPYING). Isso é compatível com usá-lo como dependência local, sem copiar o código do EternaJS.

O EternaFold upstream disponibiliza licença BSD de três cláusulas ([LICENSE](https://github.com/WaymentSteeleLab/EternaFold/blob/master/LICENSE)), mas a captura não registra revisão/build dos WASM. A equivalência da cópia compilada do site e a licença dos pesos/modelos ainda não foram confirmadas. O Eterna informa ainda que uso comercial da plataforma exige licença: [comunicado no fórum oficial](https://forum.eternagame.org/t/report-on-approach-from-job-recruiters-in-may/5608).

Limites da PoC: dot-bracket sem pseudonós, um estado simples para busca, só restrições de mutação, engine ViennaRNA em versão/parametrização não comparada ao folder do puzzle, busca local limitada e nenhum acesso ao servidor. As próximas condições para a prova real são o JSON `data.puzzle` do ID 11098074 e um `RNAfold` instalável/acessível; depois disso, ainda é necessário comparar a versão/modelo de Vienna com o folder selecionado antes de afirmar equivalência.

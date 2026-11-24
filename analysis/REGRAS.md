# Eterna — regras reconstruídas

## Escopo e confiança

- **CONFIRMADO** — presente no código capturado.
- **INFERIDO** — conclusão direta da composição de funções, mas não verificada contra uma resposta real do servidor.
- **DESCONHECIDO** — os arquivos não permitem concluir.

A captura de JavaScript aponta para `https://eternagame.org/eternajs/dist/prod/index.html?puzzle=11098074` e registra 41 recursos em `dataEternal/eterna-javascript.json` (`capturedAt` 2026-11-14). O código principal do jogo é o recurso `files[17]`, `main.cec8f11d0604bd505198.js`; a captura HAR está em `dataEternal/eternagame.org.har`. Os bundles estão minificados e não incluem source maps. Os nomes de função abaixo são as chaves de método preservadas no bundle; pesquise esses nomes no conteúdo de `files[17]`.

## O que é um puzzle

**CONFIRMADO.** `PuzzleManager.parsePuzzle` converte a resposta `data.puzzle` em um objeto `Puzzle` (classe minificada `qE`). Os campos lidos incluem `id`, `title`, `type`, `username`, `body`, `locks`, `objective`, `beginseq`, `saved_sequence`, `usetails`, `folder`, `reward`, `ui-specs`, `next-puzzle`, `last-round`, `check_hairpin`, `barcode_start`, `barcode_length`, `num-submissions`, `rscript`/`events`, `hint`, `max-votes`, `3d_structure` e `constraints`.

A representação central é:

1. **Sequência** de RNA, em alfabeto `A`, `U`, `G`, `C`.
2. **Um ou mais estados-alvo** em `objective`, cada qual contendo pelo menos `secstruct` e podendo incluir condições de estrutura, sequência, oligos, pseudonó, aptâmero, clamps e outras propriedades. Sem `objective`, usa-se `secstruct` como único alvo.
3. **Bases travadas**: `locks` é convertido em máscara (`x` = travada). Se não vier máscara, a classe `Puzzle.puzzleLocks` cria uma máscara sem travas para a estrutura comum.
4. **Restrições de puzzle**, se houver, decodificadas a partir de `constraints`.
5. **Motor de folding** (`folder`) e opções como caudas, barcode e script, conforme o desafio.

`Puzzle.objective` deriva os estados secundários da lista de condições. `Puzzle.getSecstruct` acrescenta as caudas padrão quando `usetails` está ativo: duas ou cinco bases iniciais e 20 bases finais. `Puzzle.getBeginningSequence` usa `beginseq`; quando ela falta, inicializa A em cada posição do alvo, acrescentando as bases de cauda definidas pelo cliente. Essas funções estão no recurso `files[17]`.

## Estado inicial e edição

**CONFIRMADO.** O estado editável é uma sequência e um estado de folding/modelagem associado. Cada posição editável pode conter uma das quatro bases. Posições travadas não podem ser pintadas nem alteradas pelas ferramentas de par, conforme `Pose.onBaseMouseDown` e `Pose.onBaseMouseMove`. O histórico é mantido em blocos undo/redo e pode ser salvo localmente; isso não é uma submissão.

**CONFIRMADO.** Em modo **Target**, a estrutura é mantida na forma-alvo para edição; **Natural** executa o folding mais estável do motor selecionado; **Estimate** mostra uma estimativa de folding em tubo de ensaio. Para `Basic`, o modo padrão é congelado; outros tipos usam o modo-alvo por padrão (`Puzzle.defaultMode`). As estimativas dependem do motor selecionado e não são, por si só, confirmação do servidor.

## Objetivo computacional

**CONFIRMADO.** O jogador procura uma sequência compatível com as travas e com as restrições do puzzle, de modo que o resultado calculado para cada estado satisfaça os objetivos aplicáveis. A restrição `SHAPE` compara pares naturais calculados com os pares-alvo, respeitando a máscara `targetAlignedStructureConstraints` (`SHAPE.evaluate`). Outras condições podem exigir um estado oposto, composição, energia, probabilidade, geometria ou condições laboratoriais.

A avaliação estrutural passa pelo motor de folding/folder configurado, não apenas por comparação de caracteres. A captura contém implementações/adaptadores chamados `Basic`, `RNApuzzler`, `Vienna`, `ContraFold`, `EternaFold`, `EternaFoldThreshknot`, `LinearFoldC`, `LinearFoldE`, `LinearFoldV`, `NuPACK`, `RibonanzaNet-SS`, `Vienna2`, `Ribotree` e `CDSfold`. `Puzzle.canUseFolder` também distingue suporte a multistrand, aptâmero, oligo e pseudonó.

## Orçamento, limites e restrições

**CONFIRMADO.** Não há um contador universal de movimentos que cobre cada clique. O custo de uma edição é zero no fluxo de edição comum; o cliente grava o histórico de alterações para telemetria e pode calcular quantas bases diferem da sequência inicial. Um orçamento explícito só existe quando o puzzle inclui uma restrição correspondente, por exemplo `MUTATION` (máximo) ou `MINMUTATION` (mínimo). No bundle minificado, `TW.evaluate` usa `sequenceDiff` entre a sequência atual e `getBeginningSequence`; as subclasses `EW` (`MUTATION`) e `PW` (`MINMUTATION`) escolhem máximo/mínimo. O cálculo ignora barcode via `getSubsequenceWithoutBarcode`.

**CONFIRMADO.** `num-submissions` é lido como `Puzzle.numSubmissions`; o navegador de soluções o apresenta como “solution slots left” para a rodada, subtraindo as soluções do jogador (`syncVotes`). Não é um orçamento de mutações nem o número máximo de edições. A captura não mostra se o servidor aplica esse limite em cada chamada de envio.

**CONFIRMADO.** Restrições são construídas por `PuzzleManager.parsePuzzle` a partir de pares nome/parâmetro separados por vírgulas. `SOFT,0` marca o puzzle como `isSoftConstraint`; o cliente ainda testa as constraints e pode pedir confirmação antes de permitir um envio com falhas. O marcador não remove regras do payload. O Galantic conserva o sinalizador, reporta cada constraint e exige todas elas satisfeitas antes de declarar uma solução local válida.

O parser reconhece as seguintes famílias de nomes de restrição (os parâmetros são específicos do puzzle):

- Estrutura/condição: `SHAPE`, `ANTISHAPE`, `STACK`, `MIN_STACK`, `MAX_LOOP`, `TLOOP`, `PSEUDOKNOT`, `CLAMP_PROB_MIN`, `CLAMP_PROB_MAX`.
- Composição/pares: `AMAX`, `UMAX`, `GMAX`, `CMAX`, `A`, `U`, `G`, `C`, `GC`, `AUMAX`, `GUMAX`, `GU`, `GCMIN`, `AU`, `PAIRS`, `BRANCHINESSMIN`, `MIN_CROSSED_PERCENT`, `CROSSED_JUNCTION_PERCENT`.
- Alterações/seleção: `MUTATION`, `MINMUTATION`, `NONLIBRARYMUTATION`, `NTSELECTED`.
- Folding/score: `TARGETEXPECTEDACCURACYMIN`, `BPPF1NATIVEMIN`, `BPPF1TARGETMIN`, `BPPF1NATIVEPKMASKMIN`, `BPPF1TARGETPKMASKMIN`, `MAXMFE`, `MINMFE`, `MAXMEANPAIREDPROB`.
- Laboratório/tempo/ligação: `TIMERMIN`, `BINDINGS`, `OLIGO_BOUND`, `OLIGO_UNBOUND`, `LAB_REQUIREMENTS`, `BARCODE`, `BOOST`.
- Regras de repetição de bases: `CONSECUTIVE_A`, `CONSECUTIVE_U`, `CONSECUTIVE_G`, `CONSECUTIVE_C`.

**CONFIRMADO.** `CONSECUTIVE_X,L` está satisfeito quando o maior trecho consecutivo de X é menor que L; o cliente reporta no tooltip “at most L−1 in a row”. `SCRIPT` delega a um script de constraint pré-carregado. Os corpos dos IDs 10863429 e 10134061 não estão nos arquivos locais, portanto seguem explicitamente não suportados.

**CONFIRMADO no subconjunto local:** `rscript` dos puzzles 11098074/75/76 foi tokenizado e contém apenas comandos de tutorial/interface (`ShowUI`, `HideUI`, destaques, setas, caixas de texto, waits, `NativeMode`, `RNAChangeMode` e `RNAEnableModification`). O preflight e o parser C aceitam somente essa whitelist, como metadado de interface; qualquer comando desconhecido permanece bloqueado. Isso não reproduz o término automatizado da tutoria nem prova aceitação oficial.

`objective[0].shift_limit` é lido pelo cliente e armazenado na pose; `shift_locks` vazio não restringe nenhuma posição. O Galantic preserva esses dados de edição como metadados e continua exigindo MFE exatamente igual ao `secstruct`, sem aceitar estruturas deslocadas. A semântica de equivalência no servidor não foi verificada. Para o 5512076, isso permite busca física local sem alterar o objetivo de estrutura.

## Pontuação, sucesso e derrota

**CONFIRMADO.** Antes do envio, o cliente calcula localmente e coloca no pedido `energy` (energia livre dividida por 100), `repetition`, `gu`, `gc` e `ua`. Em puzzles experimentais também envia `melt`. O cliente calcula métricas usando o folder ativo e restrições podem consultar acurácia esperada, pares de bases, energia e outros parâmetros.

**DESCONHECIDO.** A fórmula de pontuação/ranking do servidor, seus arredondamentos e como converte essas métricas em classificação não estão nos arquivos. `pointsrank=true` é uma opção enviada em puzzle não experimental, não a fórmula de pontuação. Não confundir o valor local de energia com uma pontuação final do servidor.

**CONFIRMADO.** Puzzles comuns podem ser enviados automaticamente quando o script termina e a validação local das restrições passa (`updateScore`/`submitCurrentPose`). O retorno do servidor alimenta o painel de missão, conquistas e próximo puzzle. O código considera o envio sem `data.error` aceito e usa `data["solution-id"]` quando fornecido. Isso não prova resultado experimental sintetizado.

**CONFIRMADO.** O tipo `Experimental` segue fluxo especial: validação estrutural, cálculo de folding/dotplot/melting point e coleta de título/comentário, anotações, dados de folding e posições selecionadas. A submissão é uma contribuição de design. Status sintetizado e resultado experimental são apresentados em funções/endpoints de laboratório; não são equivalentes a “puzzle resolvido” nem há evidência nesta captura de que uma contribuição tenha sido sintetizada com sucesso.

**DESCONHECIDO.** Não há regra universal de derrota observável. `TIMERMIN` é uma constraint hard que fica satisfeita quando o tempo decorrido alcança seu parâmetro (`evaluate` retorna `max(1000*timeLimit-elapsed,0) <= 0`); portanto, o nome e a implementação não justificam tratá-la como orçamento regressivo universal.

## Diferenças por tipo

**CONFIRMADO.** O bundle enumera `Basic`, `SwitchBasic`, `Challenge`, `Experimental` e `Progression` (`GE`). O tipo seleciona modo padrão, interface e dados: `Basic` começa congelado; `Challenge` pode importar `saved_sequence`; todos podem ter objetivos e constraints; o modo `Experimental` envia campos adicionais de contribuição e pode exigir motor compatível. `LAB_REQUIREMENTS`, barcode, oligos, pseudonós, scripts, boosters, número de soluções e condições multestado são regras específicas, não universais.

**DESCONHECIDO.** A captura não inclui o objeto de puzzle `11098074`, então não permite dizer qual tipo, orçamento, condições ou objetivo específico esse puzzle tinha.

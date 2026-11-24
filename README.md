# Galantic

Solver de RNA em C com montagem por componentes, reparo estrutural e busca sistemática persistente para o modelo local suportado. A biblioteca permanece independente, com validação física pelo ViennaRNA. O protótipo anterior permanece disponível em `eterna-solve` para comparação.

Restrições de pares nativas: `AU`/`GU` são mínimos, `GC` é máximo; `AUMAX`, `GUMAX` e `GCMIN` fornecem os limites complementares. Também são aplicadas cotas de bases e `CONSECUTIVE_X,L` (maior corrida de X estritamente menor que L). `SOFT` é retido como sinalizador do puzzle e não apaga nem ignora constraints: candidatos locais ainda precisam satisfazer todas as regras para serem declarados válidos. Scripts de tutorial compostos só por comandos de interface conhecidos são registrados como metadados; comandos desconhecidos e constraints `SCRIPT` continuam bloqueando a solução completa. `SHAPE,0` compara a MFE com o alvo. Veja [analysis/RESTRICOES_DE_PARES.md](analysis/RESTRICOES_DE_PARES.md).

Requer compilador C11, `make`, `pkg-config` e `json-c`. Os testes de integração e benchmarks usam Python 3; a resolução executa inteiramente em C. RNAfold é necessário para validação física; RNAeval é opcional para custos locais e energia do alvo.

O solver foi testado uma vez com arquivos de puzzles do Eterna. Como os IDs desses arquivos são temporários, puzzles e resultados ficam em `local-data/`, fora do repositório. Sem esse corpus local, os testes de integração correspondentes são ignorados e os benchmarks reais precisam dos arquivos locais; os testes com fixtures continuam disponíveis.


## Nota do desenvolvedor
	O Galantic nasceu de uma proposta relativamente simples: desenvolver um resolvedor de estruturas de RNA que fosse leve e eficiente
capaz de resolver problemas enormes sem infraestrutura computacional absurda. A ideia é construir algo edge sem precisar de um servidor pra pensar
Jeito de tomar decisões é fortemente baseado na ideia por traz do Derisor meu bot capaz de tomar decisões em grandes espaços combinatorios

Me deparei com a Grande dificuldade de pesquisar sobre o tema, alguns dados não são facilitados e LLMs normalmente se recusam a ajudar, já consegue
resolver puzzles medios e avançados mas ainda é derrotado pelo "hard group"mesmo assim quase conclusão nos testes como recursos modestos
precisaremos de mais estudos pra continuar no futuro mas será uma tarefa sem fins lucrativos quando tiver algum tempo livre
 


```bash
make
mkdir -p data
./build/galantic-library build --max-size 16MiB --output data/galantic.glb
./build/galantic-library verify data/galantic.glb
./build/galantic-solve fixtures/components_multiloop.json --library data/galantic.glb --out resultado.json
```

Configure `RNAFOLD_BIN` e `RNAEVAL_BIN` se os executáveis não estiverem no PATH. Nesta máquina, RNAfold 2.8.0 está no PATH e RNAeval está em `/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval`:

```bash
RNAEVAL_BIN=/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval make test
```

As estruturas sintéticas de hairpin, bulge, loop interno e multiloop foram resolvidas e verificadas. Há um caso separado de reparo de haste após conflito físico. Consulte o contrato e os limites em [analysis/MOTOR_ESTRUTURAL.md](analysis/MOTOR_ESTRUTURAL.md) e o formato persistente em [analysis/BIBLIOTECA_GLB.md](analysis/BIBLIOTECA_GLB.md).

```bash
./build/galantic-library inspect data/galantic.glb
./build/galantic-library update --max-size 128MiB --output data/galantic.glb
./build/galantic-solve fixtures/components_multiloop.json --library data/galantic.glb \
  --candidate-limit 32 --cache-size 4KiB --max-folds 64 --max-evals 128 --out multiloop.json
```

`--no-fold` executa somente construção e restrições, sem processos físicos. `--max-evals` limita as avaliações locais de componentes; a sequência selecionada pode receber mais uma avaliação do alvo e uma decomposição final. `--fold-timeout` limita cada processo físico. Falha de construção limitada não significa prova de impossibilidade. O core aceita estruturas `.()` sem pseudonós de 1 a 2.048 posições; cada registro GLB mantém o seu próprio `max_len`, e a montagem permanece limitada/heurística. O GLB original de 512 posições continua legível e preservado.

O refinamento das interfaces lógicas e da reutilização de instanciações, com testes e comparação controlada contra o código anterior, está em [analysis/REFINAMENTO_COMPONENTES.md](analysis/REFINAMENTO_COMPONENTES.md).

A evolução compatível da GLB acrescenta famílias locais e fallback CSP com
retrocesso, inclusive com uma biblioteca vazia válida. O formato v1 e seus 306
registros permanecem iguais. O solver usa `--glb-mode expanded` por padrão;
`--glb-mode fallback` acrescenta somente recuperação de lacunas, e
`--glb-mode legacy` reproduz a seleção anterior. Os limites locais são
`--local-candidates 8 --local-nodes 4096` por estado de entrada. Novos candidatos
podem mudar os resultados de uma fronteira limitada; cobertura maior não implica
F1 maior. Veja [o relatório técnico e benchmarks](analysis/EVOLUCAO_GLB.md).

```bash
make test
RNAEVAL_BIN=/caminho/para/RNAeval python3 tests/benchmark_glb.py
```

O benchmark recompila o v4 arquivado e compara os quatro modos com os mesmos
limites de RNAfold/RNAeval. As verificações físicas de auditoria são
contabilizadas separadamente.

## Finalização e debug

Com `--finish-folds N`, o solver pode reservar até N dobramentos livres
para uma etapa guiada por energia. Candidatos ainda distantes do alvo usam
essa reserva na busca estrutural. `--finish-evals M` limita as chamadas ao
RNAeval nessa etapa. O resultado passa pela validação normal com RNAfold
livre e as restrições do puzzle.

```bash
GALANTIC_TRACE=/tmp/galantic-finalizacao.ndjson \
  ./build/galantic-solve fixtures/finishing_bulge.json --library data/galantic.glb \
  --candidate-limit 8 --max-evals 16 --max-folds 12 --finish-folds 4 --finish-evals 64
```

O trace NDJSON é opcional e requer caminho novo. `GALANTIC_TRACE_LIMIT`
controla seu tamanho em eventos. Compile com `-DGL_DISABLE_TRACE` para
remover o debug do binário. O relatório reúne resultados, benchmarks e
os obstáculos que permanecem no corpus. [Evolução e auditoria do motor](analysis/EVOLUCAO_MOTOR_2026-11-24.md)

### Busca e verificação de motivos com RNAlib

O binário opcional usa a biblioteca estática do ViennaRNA. A busca parte do
melhor candidato da montagem e explora mudanças em pares e bases livres,
usando a diferença de energia entre o alvo e a MFE. Uma proposta pode trocar
dois pares de categoria simultaneamente para respeitar cotas como `GC,6`.
Cada proposta passa pelas regras locais antes do dobramento. O candidato
selecionado passa por RNAfold livre antes de poder ser aceito.

```bash
make build/galantic-solve-vrna
./build/galantic-solve-vrna fixtures/finishing_bulge.json --library data/galantic.glb \
  --candidate-limit 8 --max-evals 16 --max-folds 16 --gap-folds 4096
```

`VIENNA_SRC` aponta para o diretório `src` da compilação do ViennaRNA.
`--gap-folds` limita os dobramentos livres da RNAlib, incluindo a semente.
O relatório conta as avaliações de energia, os resultados reaproveitados
e até um dobramento de auditoria no RNAfold. `--gap-seed` define a semente
determinística da busca. `--gap-start ARQUIVO` usa uma sequência anterior em
texto simples depois de conferir as restrições do puzzle.

`--motif-folds N` tem orçamento próprio. Ele examina trechos de até 16 bases
delimitados por um par do alvo. Para cada atribuição canônica de um trecho,
mantém esse par fechado e procura uma alternativa com energia estritamente
menor. Quando todas as atribuições admitem uma alternativa, o relatório
emite `UNSAT_RNALIB_DEFAULTS` para o modelo vinculado. Como o par de fechamento
é preservado, a substituição mantém os termos de energia externos ao trecho.
Empates e verificação parcial deixam o resultado inconclusivo. [Documentação da RNAlib sobre energia](https://viennarna.readthedocs.io/latest/api/eval.html) · [Restrições de estrutura](https://viennarna.readthedocs.io/latest/api/grammar_constraints.html)

```bash
./build/galantic-solve-vrna fixtures/components_hairpin.json --library data/galantic.glb \
  --max-folds 0 --motif-folds 200000
make test-vrna
python3 tests/benchmark_downloaded.py --solver build/galantic-solve-vrna \
  --repeat 1 --gap-folds 4096 --motif-folds 200000 \
  --output /tmp/galantic-benchmark-rnalib.json
```

## Pesquisa persistente

`--research` ativa um motor separado do fluxo legado e da GLB v1. Ele mantém
campeões, especialistas, diversidade, resolvedores de conflitos e uma fila com
reserva por estratégia. Candidatos de F1 inferior continuam disponíveis como
pais e doadores. A recombinação transplanta componentes e as duas fitas das
hastes, aplica reparo CSP com quotas globais e exige novo dobramento do RNA
completo, salvo quando a sequência e o contexto já foram avaliados.

```bash
./build/galantic-solve fixtures/components_multiloop.json --library data/galantic.glb \
  --research --research-state pesquisa-local.json \
  --research-rnafold /home/samuelm/.local/bin/RNAfold \
  --candidate-limit 128 --research-seed 1 --max-folds 64
```

Repita o comando com o mesmo estado para continuar com mais 64 folds, aproveitando
os resultados já registrados. O relatório inclui `resume_command`, diagnóstico
por candidato, histórico e pendências. `--max-folds` é o orçamento novo da
execução; chamadas anteriores permanecem contabilizadas no total. O checkpoint é
atômico e protegido contra escritores concorrentes. SIGINT/SIGTERM encerram no
próximo ponto seguro; uma avaliação interrompida sem resultado persistido pode
receber uma única repetição, novamente cobrada no orçamento.

`--research-strategies glb,csp,parametric,mutation,recombination,conflict,diversity`
e `--research-selection niches|quality` permitem experimentos e ablações. O
controlador reserva exploração e redistribui avaliações segundo progresso
observado; esse crédito operacional não é prova científica de superioridade.
Os limites incluem `--research-nodes`, `--research-packet`,
`--research-max-steps`, `--research-seconds`, `--research-max-candidates`,
`--research-memory` e `--research-max-state`. O limite de memória combina
alocações limitadas e guarda de RSS, com reserva para serialização; não é um
limite rígido do sistema operacional.

`--research-import arquivo.json` aceita propostas de relatórios legados,
relatórios de pesquisa e arquivos de estado. Resultados físicos importados
não são aceitos automaticamente: as sequências passam por validação local e
ficam pendentes de avaliação no contexto atual. Para reutilizar resultados
verificados sem dobrá-los novamente, retome o próprio estado compatível.

Uma estrutura exata com restrições suportadas satisfeitas é sucesso **local**.
Requisitos não suportados e aceitação Eterna continuam pendentes; não há
submissão automática. Consulte [o relatório de pesquisa persistente](analysis/PERSISTENT_RESEARCH.md).

```bash
RNAFOLD_BIN=/caminho/RNAfold RNAEVAL_BIN=/caminho/RNAeval make test
python3 tests/benchmark_research.py
```

O crédito padrão (`--research-credit contributions`) recompensa conhecimento
estrutural novo; remoções de conflitos só recebem bônus quando acompanhadas de
novas contribuições. `--research-credit transitions` mantém a ablação que
recompensa qualquer remoção observada. Essa comparação expôs ciclos de crédito
sem melhora física e está incluída no relatório.

## Três motores e exploração completa do modelo local

`--systematic` coopera com a pesquisa existente: A monta por GLB/CSP, C repara
conflitos observados e B explora uma partição determinística de todo o domínio
canônico suportado. Campeões e especialistas orientam B sem eliminar alternativas.
A busca usa propagação necessária e escolha de variáveis por domínio; fronteiras
heurísticas e ausência de templates não limitam sua cobertura.

```bash
./build/galantic-solve fixtures/components_multiloop.json --library data/galantic.glb \
  --systematic --research-state pesquisa-nova.json \
  --research-rnafold /home/samuelm/.local/bin/RNAfold \
  --candidate-limit 128 --max-folds 64 --systematic-nodes 100000 \
  --research-max-steps 2000 --research-memory 512MiB --research-max-state 512MiB
```

Repita o comando para continuar, com parcelas novas de folds e nós. Preserve
`pesquisa-nova.json` **e** `pesquisa-nova.json.evidence/`. O leitor importa estados
v1; com B, grava v2 para impedir que um executável antigo elimine o cursor.
Os checkpoints de pesquisa são dados locais e não são distribuídos no repositório.

`--systematic-only` isola B; `--systematic-share N` reserva sua participação;
`--systematic-disk-budget BYTES` limita gravações da execução. Arquivo RAM cheio
pausa A/C e mantém B. `--fold-timeout 0` permite chamadas físicas sem timeout,
continuando interruptível. `--target-evals N` compara, opcionalmente, a energia
do alvo completo e da estrutura concorrente com RNAeval, contabilizado à parte.

Os estados são `SOLVED_LOCAL`, `INCOMPLETE`, `UNSAT_LOCAL` e `UNSUPPORTED`;
`SOLVED_OFFICIAL` fica reservado à aceitação externa comprovada. Orçamento,
erro físico ou interrupção deixam a busca pendente. Cobertura completa é
verificada por partição e contadores exatos; SHAPE e outras regras desconhecidas
impedem declarar completude do puzzle. F1 alto e energia empatada não bastam.

O [relatório dos três motores](analysis/THREE_ENGINES.md) apresenta o modelo,
o argumento de cobertura, limitações, testes exaustivos independentes e
sanitizadores.
Reprodução: `python3 tests/benchmark_systematic.py --output DIRETORIO_NOVO`.

O [estudo de finalização com ViennaRNA](analysis/FINALIZACAO_VIENNARNA.md)
compara maneiras de selecionar reparos sob cotas de pares.

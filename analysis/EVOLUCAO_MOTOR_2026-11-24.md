# Evolução e auditoria do motor Galantic

O corpus contém oito puzzles baixados. Três aulas continuam com estrutura
exata e todas as regras locais satisfeitas no ViennaRNA 2.8.0. Três desafios
continuam sem estrutura exata e dois ficaram bloqueados no preflight. O
finalizador em C recuperou um par que faltava no caso sintético de regressão,
usando 13 dobramentos livres dentro do mesmo teto de 16. Os três casos
sintéticos reservados para validação após o desenvolvimento também passaram.
Benchmark com a política adaptativa

## Instrumentação

`GALANTIC_TRACE` aponta para um arquivo NDJSON novo. Cada evento tem estágio,
tipo, ordem e tempo desde o início. O arquivo registra regras carregadas,
propagação inicial, junções e descartes do montador, famílias e limites do CSP
local, propostas de reparo e suas mutações, conflitos de parceiros, escolhas do
escalonador, ramos do motor B, resultados físicos e diferenças de energia
quando avaliadas. As coordenadas dos eventos são base zero. O limite padrão é
100.000 eventos, controlado por `GALANTIC_TRACE_LIMIT`. Ao exceder o limite, o
arquivo inclui um evento final `limit_reached`.

O trace de debug vem desativado. A compilação com `-DGL_DISABLE_TRACE` remove as
chamadas e os símbolos correspondentes. O relatório normal continua com o
contrato de produção, incluindo orçamentos, resultados físicos e evidências de
validade. [Interface do trace](../src/galantic.h) · [Gravação dos eventos](../src/common.c)

## Ciclos de engenharia

1. O benchmark histórico esperava código 1 nas duas primeiras aulas, embora
   ambas já retornassem sucesso. Corrigi a expectativa para exigir solução
   local e passei a gerar as bibliotecas do benchmark sob o diretório de
   saída. A auditoria do corpus usa a GLB existente e registra hashes do
   executável, da biblioteca e dos puzzles. [Benchmark histórico](../tests/benchmark.py) · [Auditoria do corpus](../tests/benchmark_downloaded.py)
2. A montagem estava dominada por contagens repetidas de contatos e
   verificações de capacidade de bases. Histogramas de sufixo passaram a
   contar contatos, stacks e relações entre componentes em tempo linear.
   Removi recomputações sobre candidatos já pontuados e o fluxo de composição
   quando todas as cotas de bases são triviais. As restrições de pares,
   mutação e domínio continuam propagadas. Quatro mil comparações com
   contagem quadrática e os oráculos do CSP conferiram equivalência.
   [Contagem de contatos](../src/compatibility.c) · [Propagação](../src/constraints.c) · [Oráculos](../tests/test_core.c)
3. O parser podia interpretar argumento vazio ou composto só por espaços
   como zero. O preflight também classificava alguns argumentos inválidos
   como suportados. Os dois agora preservam campos vazios e auditam os
   argumentos, inclusive a fronteira do nome de comandos de tutorial.
   O solver segue avaliando outros candidatos quando um processo retorna
   sucesso com uma saída física malformada. Um timeout continua respeitando
   o orçamento da chamada. [Parser](../src/puzzle.c) · [Preflight](../tools/puzzle_preflight.py) · [Testes de integração](../tests/integration.py)
4. O caso sintético de um par ausente revelou uma lacuna de finalização nas
   bases vizinhas da interface. O novo estágio considera esses vizinhos e
   troca pares-alvo como unidades. O validador do Galantic filtra cada
   proposta antes do RNAeval. O RNAeval ordena propostas pela diferença de
   energia entre o alvo e um rival fixo. Cada proposta selecionada passa por
   novo RNAfold livre para medir o resultado observado. [Finalizador](../src/finish.c)
5. A primeira política reservava quatro dobramentos independentemente da
   distância do alvo. No 5701158, o F1 caiu de 0,23810 para 0,16260 no
   benchmark a frio. A versão preservada só reserva chamadas quando a soma
   de pares ausentes e incorretos é de até um oitavo dos pares-alvo, arredondado
   para baixo com mínimo de um. Antes disso, o montador pode consumir a
   reserva. Os três desafios em aberto voltaram a reproduzir o histórico do
   controle. O caso de regressão ainda passou com 13 chamadas livres e 26
   avaliações de energia de estruturas fixas. O tempo mediano no caso
   sintético foi de 113 para 161 ms em relação ao controle atual.
   Experimento com reserva fixa · Reserva adaptativa

### Comparação a frio

Três repetições, ordem alternada, oito candidatos de montagem, teto de 16
dobramentos livres e 16 avaliações locais de componentes. A variante de
finalização usou 12 chamadas iniciais, quatro reservadas e até 64 chamadas
adicionais de RNAeval. Os números abaixo são medianas do baseline e do
motor atual sem finalização. Os candidatos e históricos de dobramento foram
idênticos nos seis puzzles avaliáveis.

| Puzzle | Montagem anterior | Montagem atual | Tempo total anterior | Tempo total atual |
| --- | ---: | ---: | ---: | ---: |
| 5512076 | 292 ms | 163 ms | 368 ms | 233 ms |
| 5701158 | 1.232 ms | 691 ms | 1.805 ms | 1.210 ms |
| 5823971 | 7.640 ms | 3.839 ms | 8.920 ms | 5.002 ms |

Os casos sintéticos 4, 5 e 6 foram reservados após a implementação e
passaram no primeiro dobramento em todos os braços. O caso 3 motivou o
finalizador e virou regressão. O ganho de fechamento foi demonstrado nesse
caso. Entradas dos casos sintéticos · [Fixture da regressão](../fixtures/finishing_bulge.json)

Uma segunda amostra independente de 16 alvos de 21 a 48 nt foi construída
com o RNAfold a partir de sequências aleatórias com seed 20261124. Todos
passaram com e sem a reserva de quatro dobramentos e com uma reserva de
estresse de 15. A montagem resolveu os 16 antes de o finalizador atuar.
Esses casos testaram ausência de regressão no fluxo completo.
Amostra independente · Teste de reserva de estresse

## Estado do corpus

| Puzzle | Evidência e obstáculo restante |
| --- | --- |
| 11098074, 11098075, 11098076 | Estrutura e regras locais conferidas de forma independente com RNAfold 2.8.0. O folder solicitado é `Vienna`. A documentação do EternaJS associa esse folder à série Vienna 1.8.5. O executável histórico não está instalado nesta sessão e a tentativa de recuperar o pacote oficial falhou na resolução DNS. |
| 5512076 | A trajetória exploratória chegou a F1 0,89474, com 17 pares corretos, três incorretos e um ausente. Uma varredura de 9.190 vizinhos cobriu todas as edições de uma variável e as edições conjuntas de duas variáveis na vizinhança de conflitos definida no experimento. O F1 se manteve. A diferença alvo–MFE do melhor candidato caiu de +13,0 para +12,9 kcal/mol. A menor diferença na varredura foi +9,1 kcal/mol, em outro candidato. |
| 5701158 | F1 0,92308, com 60 pares corretos e dez ausentes. A trajetória exploratória reduziu a diferença alvo–MFE do melhor candidato de +6,2 para +5,8 kcal/mol, com 384 dobramentos incluindo a semente. A enumeração histórica cobriu 1.048.576 atribuições nas pontas das duas hastes ausentes, com as demais posições fixadas, e nenhuma atingiu o alvo. |
| 5823971 | A retomada em uma cópia do checkpoint consumiu 16 novos dobramentos, 72 no total. O melhor F1 permaneceu em 0,65021, com 79 pares corretos, 33 incorretos e 52 ausentes. Uma execução exploratória de RNAinverse a partir do candidato frio excedeu 240 s. |
| 13570997 | 1.317 nt, requer `LinearFoldE` e os scripts `10863429` e `10134061`. O preflight registrou as duas regras externas e a ausência do folder antes de qualquer avaliação física no benchmark. |
| 13567801 | 5.193 nt, os mesmos requisitos externos e o limite estrutural atual de 2.048 nt. O preflight leu todo o alvo e registrou o bloqueio antes de qualquer avaliação física no benchmark. |

### Auditoria das regras visíveis do 13567801

As telas do Eterna mostram a estrutura-alvo, um requisito de mutação e
três limites de repetição. O arquivo baixado codifica esses limites com
comparação estrita. O preflight agora inclui o máximo em bases diretamente
na saída, ao lado do argumento original.

| Limite visível | Regra no JSON | Maior corrida permitida |
| --- | --- | ---: |
| U | `CONSECUTIVE_U,4` | 3 |
| A | `CONSECUTIVE_A,5` | 4 |
| G | `CONSECUTIVE_G,6` | 5 |

O anúncio do Eterna de 14 de setembro de 2024 descreve essas três regras
como avisos de submissão daquele laboratório. Para o critério local
solicitado, o Galantic continua exigindo que sejam satisfeitas. Os dois
`SCRIPT` continuam pendentes no relatório. Os números de Degscore, uso de
códons e G+C exibidos na tela, por si só, não estabelecem limites de
aprovação. [Anúncio do Eterna](https://eternagame.org/news)

O Eterna incentiva automação por meio de Boosters. O anúncio identifica o
puzzle longo como parte de um experimento de estabilidade de uma candidata
a vacina de mRNA contra COVID-19. A auditoria aqui leu metadados e o
dot-bracket. [Boosters do Eterna](https://eternagame.org/about) · [Anúncio do laboratório](https://eternagame.org/news)

Para o benchmark sintético de escala, o artigo do LinearFold mostra como
limitar estados residentes com uma fronteira de largura fixa. O Galantic
já usa fronteiras, mas a largura delas não limita o tamanho da representação
dos componentes. Um teste de layout em C mediu `sizeof(Component)` de
24.624 bytes no build atual. Uma projeção de layout com `GL_MAX=5193`
resultou em uma reserva de **617,75 MiB** para o vetor de componentes e
**25,72 MiB** para a matriz de conflitos na pilha. O limite de pilha na
sessão é 8 MiB. Esses valores vêm de `sizeof` para os dois layouts, sem
alocar o vetor nem executar o solver com o limite aumentado. Para medir a
montagem em alvos sintéticos não codificantes, o critério de comparação é
preservar o mapa de pares e o histórico de dobramento livre enquanto se
mede tempo e pico de memória. [Artigo do LinearFold](https://doi.org/10.1093/bioinformatics/btz375) · [Layout dos componentes](../src/galantic.h) · [Matriz de conflitos](../src/solve_main.c)

As avaliações independentes dos candidatos em aberto confirmaram que
40 dos 52 pares ausentes no 5823971 tocam um contato não alvo e que o alvo
está a +32,3 kcal/mol da MFE. No 5512076, o par ausente disputa uma de suas
pontas com um contato não alvo. No 5701158, as dez ausências acontecem em
uma MFE sem contatos não alvo. Isso explica por que um operador que só
remove contatos observados atende a um subconjunto desses casos.
Diferenças físicas recontadas

A busca em vizinhanças e os orçamentos finitos delimitam o que foi
examinado. A decisão sobre impossibilidade global dos desafios em aberto
permanece indeterminada. [Escopo dos folders Eterna](https://github.com/eternagame/EternaJS/blob/dev/lib/README.md) · Varredura do 5512076 · Auditoria da região do 5701158 · Retomada do 5823971

## Reprodução

Use ViennaRNA 2.8.0 com `RNAFOLD_BIN` e `RNAEVAL_BIN` apontando para os
executáveis. O baseline arquivado é o binário Linux capturado antes da
intervenção, na ausência de metadados Git neste workspace.

```bash
make -j3 test
python3 tests/benchmark.py --output /tmp/galantic-benchmark-classico

case_dir=local-data/results/engineering-baseline
trial_dir=$(mktemp -d)
gzip -dc "$case_dir/galantic-solve-before.gz" > "$trial_dir/galantic-before"
chmod +x "$trial_dir/galantic-before"
holdouts=()
for puzzle in "$case_dir"/holdout/*.json; do holdouts+=(--holdout "$puzzle"); done
python3 tests/benchmark_downloaded.py --baseline "$trial_dir/galantic-before" \
  --finish-folds 4 --finish-evals 64 --output "$trial_dir/corpus.json" "${holdouts[@]}"

GALANTIC_TRACE="$trial_dir/finalizacao.ndjson" GALANTIC_TRACE_LIMIT=20000 \
  build/galantic-solve fixtures/finishing_bulge.json --library data/galantic.glb \
  --candidate-limit 8 --max-evals 16 --max-folds 12 --finish-folds 4 --finish-evals 64
```

Para a segunda amostra, passe os arquivos de
`local-data/results/engineering-baseline/independent-holdout/` como
`--holdout` e use `--holdout-only --repeat 1` sem baseline externo.

Para reproduzir os ensaios de vizinhança, defina `VIENNA_SRC` como a pasta
`src` de uma compilação ViennaRNA 2.8.0 com RNAlib estática:

```bash
cc -O2 -shared -fPIC -I"$VIENNA_SRC" tests/vienna_gap_oracle.c \
  "$VIENNA_SRC/ViennaRNA/.libs/libRNA.a" -fopenmp -pthread -lmpfr -lgmp -lm \
  -o "$trial_dir/vienna-gap.so"
python3 tests/benchmark_gap_exploration.py anneal local-data/puzzles/puzzle-5512076.json \
  "$case_dir/seed-5512076.json" --library "$trial_dir/vienna-gap.so" \
  --output "$trial_dir/anneal-5512076.json"
python3 tests/benchmark_gap_exploration.py scan local-data/puzzles/puzzle-5512076.json \
  "$trial_dir/anneal-5512076.json" --library "$trial_dir/vienna-gap.so" \
  --output "$trial_dir/scan-5512076.json"
python3 tests/benchmark_gap_exploration.py anneal local-data/puzzles/puzzle-5701158.json \
  local-data/results/diagnostic-scale/5701158-recombine-cap1/best-sequence.txt \
  --budget 384 --library "$trial_dir/vienna-gap.so" --output "$trial_dir/anneal-5701158.json"
```

Esses ensaios registram uma avaliação de energia do alvo por dobramento
livre. As trajetórias exploratórias ficam no benchmark. O motor de produção
e o finalizador permanecem em C. Resultados do 5512076 · Resultados do 5701158

`make test` passou, incluindo os 350 oráculos da pesquisa sistemática.
ASan/UBSan passaram no reparo, na pesquisa sistemática e na regressão do
finalizador com trace ativo. O LeakSanitizer ficou desabilitado nesse ambiente.
O binário compilado com `GL_DISABLE_TRACE` resolveu a mesma regressão e
ignorou a variável `GALANTIC_TRACE`.

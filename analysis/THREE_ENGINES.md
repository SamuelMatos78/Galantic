# Galantic: três motores e cobertura sistemática do modelo local

## Escopo e auditoria da arquitetura

Esta evolução preserva a implementação C existente. A pesquisa é ativada explicitamente; o caminho legado de `galantic-solve`, a GLB v1 e os geradores existentes continuam disponíveis. O código anterior à evolução está em `baselines/persistent-research.tar.gz`.

A auditoria encontrou os seguintes mecanismos reais:

| Mecanismo | Antes | Evolução |
|---|---|---|
| GLB v1, famílias paramétricas, montagem, fallback CSP | Já implementados, com fronteiras locais limitadas | Reutilizados como Motor A; nenhuma exclusão do espaço de B depende da biblioteca |
| CSP e quotas globais | Propagação, fluxos residuais, limites de mutação, construção limitada | Propagador necessário separado para B, sem usar custos físicos, risco, beam ou orçamento local como prova |
| RNAfold e diagnóstico | MFE completo, TP/FP/FN, hastes, componentes e conflitos | Evidência compartilhada e durável; erro físico mantém a sequência pendente |
| Pesquisa persistente | Checkpoint v1, RNG, sete estratégias, histórico e deduplicação em RAM | Leitura de v1 e escrita v2 quando existe cursor; diário físico independente da RAM |
| Campeões, especialistas e diversidade | Já implementados; candidatos de F1 inferior podem contribuir | Continuam alimentando A/C e passam a orientar as escolhas futuras de B |
| Recombinação e mutações | Componentes, duas fitas, interfaces e reparo CSP | Preservadas; C prioriza posições livres capturadas por contatos concorrentes e substituições coordenadas |
| Esgotamento | Arquivo cheio, tentativas vazias e limites interrompiam a pesquisa | Apenas A/C são pausados nesses casos; B pode continuar e conservar o melhor candidato fora da RAM |
| Garantia | Nenhuma cobertura exaustiva | Partição persistente e contadores exatos para o modelo local formalizado abaixo |

Os módulos novos são `src/systematic.c`, `src/evidence.c` e `src/reverse.c`; a integração usa `research.c`, `research_state.c` e as estruturas anteriores. Não foi criado um segundo montador monolítico.

A GLB permanece com 306 registros, 5.024 bytes e SHA256 `3c02d6452e49066f4b4c79a5a5ad4bd8735f734fd4e42df9d3f83794d06add75`. Nenhum candidato físico ou solução de puzzle foi adicionado à biblioteca. A investigação e os testes das famílias paramétricas e do fallback, realizados na evolução anterior, continuam documentados em `EVOLUCAO_GLB.md`.

## Modelo formal e estados

O domínio desta garantia é uma única estrutura `.()` sem pseudonós, de 1 a 512 posições. O alfabeto é A/U/G/C. Cada par-alvo deve ser um dos seis pares orientados GC, CG, AU, UA, GU, UG. Aplicam-se locks, domínios por posição, máscaras orientadas, quotas de bases, quotas de tipos de pares-alvo e intervalo de mutações reconhecidos pelo parser. Quotas de pares contam cada extremidade esquerda uma vez, independentemente de componentes ou interfaces compartilhados.

A propriedade física é **a estrutura escolhida pelo executável RNAfold determinístico identificado no contexto ser exatamente o alvo**, a 37 °C, dangles=2, com os parâmetros instalados identificados pelo ambiente. Isto define um predicado local. Ter o alvo entre minimizadores empatados ou obter diferença energética zero não é suficiente. Não se prova o comportamento biológico, nem a aceitação pelo Eterna.

| Estado | Significado |
|---|---|
| `SOLVED_LOCAL` | Sequência admissível, resultado físico completo exato, todas as regras obrigatórias reconhecidas satisfeitas e nenhuma regra obrigatória desconhecida |
| `SOLVED_OFFICIAL` | Reservado à aceitação externa verificada; não é emitido nesta implementação sem validador oficial |
| `INCOMPLETE` | Busca apoiada ainda aberta, ou folha física não resolvida, após orçamento/sinal/recurso/erro |
| `UNSAT_LOCAL` | Contradição por restrições necessárias ou domínio suportado inteiramente fechado sem solução física, sem requisitos obrigatórios desconhecidos |
| `UNSUPPORTED` | Existe requisito obrigatório não verificável; tem precedência sobre a conclusão do puzzle completo |

`--systematic` usa esses estados em `status` e `solver_status`. `--research` isolado mantém seus rótulos históricos em `status` para compatibilidade, e também informa `solver_status`. `supported_local_objectives_satisfied`, a camada E e as pendências externas permitem distinguir um alvo local exato de uma solução completa quando há requisitos desconhecidos. `all_objectives_verified` permanece falso enquanto não houver aceitação oficial.

SHAPE, `rscript` e os metadados oficiais que o parser sinaliza como não suportados permanecem pendentes. O puzzle 5701158 contém SHAPE e metadado `type` não suportados. Sua exploração registra progresso do domínio suportado, mas não reivindica completude para todas as regras do puzzle.

## Motor B: algoritmo e argumento de cobertura

A enumeração usa variáveis atômicas: uma variável de até seis valores por par-alvo e uma de até quatro valores por posição livre. Locks e domínios eliminam valores inicialmente impossíveis. Seja V o produto cartesiano dessas alternativas e D o subconjunto que satisfaz todas as restrições locais suportadas. A garantia física é decidir o predicado RNAfold para todas as sequências de D, salvo parada antecipada por uma solução.

Em cada nó, `constraints_necessary` aplica consistência entre pares e domínios, limites certos/possíveis de composição e mutação, fluxo de capacidade para quotas de bases e fluxo de tipos de pares. Esses fluxos relaxam correlações: toda conclusão completa válida induz uma atribuição viável em cada fluxo. Portanto, inviabilidade de qualquer relaxação implica inviabilidade do prefixo. Os intervalos de mutação também contêm a contagem de toda conclusão. Não são usadas energia, risco, compatibilidade com templates, preferências de loop, fronteiras limitadas, fracasso de CSP limitado, nem simetrias não demonstradas para podar B.

A próxima variável é escolhida por menor domínio propagado; empates podem priorizar regiões fisicamente incorretas. O campeão e especialistas sugerem a ordem das letras. A lista original inteira de alternativas é mantida em cada frame, inclusive valores que serão refutados pela propagação no filho. A ordem do frame é persistida: uma descoberta posterior não remove irmãos pendentes.

A prova é por indução na árvore de busca:

1. Os filhos de um frame particionam seu cilindro de atribuições por valores distintos de uma variável ainda livre.
2. Uma poda necessária fecha exatamente o volume do cilindro, calculado pelo produto dos domínios iniciais das variáveis ainda livres.
3. Uma folha só é fechada após uma resposta física válida conhecida e gravada de forma durável. Erro, timeout, saída inválida ou ausência de espaço não contam como resposta negativa.
4. O cursor salva o ramo ativo, a alternativa seguinte de cada ancestral e o candidato pendente. A retomada conserva essa partição, mesmo se os orçamentos mudarem.
5. Mantém-se `closed = pruned_mass + leaves` e `closed + open = total`, com `open` reconstruído dos irmãos pendentes e do ramo ativo. O leitor rejeita cursores inconsistentes. Esgotamento exige prefixo vazio, profundidade zero e `closed == total`.
6. A árvore é finita; cada frame avança sem voltar a alternativas já fechadas. Com recursos suficientes, oráculo que termine e sessões retomadas de checkpoints íntegros, toda atribuição de D é examinada. A/C mudam a velocidade e a ordem, sem reduzir essa cobertura.

Os contadores de prova usam 40 limbs de base 10^9, ou 360 dígitos. Essa capacidade excede `(512+1)*4^512`, incluindo o número de nós da árvore. Há uma asserção estática para rever o limite se GL_MAX aumentar. Contadores operacionais antigos de 64 bits não controlam o fechamento: os orçamentos de folds e nós são novos a cada execução.

`total` e `closed` medem **atribuições do produto V**, incluindo cilindros inviáveis provados. `leaves` mede sequências de D resolvidas fisicamente. Não se deve ler `closed/total` como fração dos RNAs fisicamente solucionáveis. `supported_domain_coverage_complete` exige esgotamento; `coverage_complete` exige também ausência de requisitos obrigatórios desconhecidos.

O escalonador reserva um passo para B a cada `--systematic-share` passos lógicos (padrão 4). Passos de geração e avaliação são limitados. Quando os aceleradores atingem capacidade ou ficam sem propostas, B recebe os passos. Limites de arquivo de candidatos, histórico e jobs não eliminam o cursor. Limites de RSS, tempo, disco, nós e avaliações produzem checkpoint e parada, não UNSAT. Um limite pode ser aumentado na execução seguinte.

Esta é uma garantia algorítmica acompanhada de testes exaustivos pequenos, não uma prova formal mecanizada do compilador, do sistema de arquivos ou do ViennaRNA. Pressupõe checkpoint confiável, integridade do armazenamento e modelo físico estável. Checksums detectam corrupção acidental, não falsificação adversarial de um certificado.

## Cooperação, reparo e energia

A/C continuam usando sete estratégias e as populações anteriores. A origem por motor é registrada em `engines` (A=1, B=2, C=4), além da estratégia, pais, doadores e operações existentes. Um candidato que B descobre entra nas populações disponíveis quando há espaço; quando a RAM está cheia, conserva-se seu resultado no diário e o campeão de B no cursor. A/C podem consultar resultados já produzidos por B sem refazer o fold. B também reutiliza evidências e os especialistas de A/C.

C parte de uma sequência compatível e do diagnóstico do RNA inteiro. Prioriza bases não pareadas no alvo que foram capturadas por contatos concorrentes, pode ampliar a operação ao loop e, depois, operar nos extremos de contatos conflitantes ou de pares ausentes. O reparo CSP existente fecha as duas extremidades de pares-alvo, respeita domínios, locks, interfaces e quotas globais. Proibir um contato concorrente é apenas uma hipótese de proposta de C; essa proibição nunca entra nas podas de B.

`--target-evals N` habilita até N chamadas RNAeval por execução. São avaliados o alvo completo e a estrutura concorrente observada com o mesmo RNAeval. Só se conserva a diferença se ambas as energias forem finitas e a energia da concorrente concordar com o MFE dentro de 0,05 kcal/mol. O fingerprint do RNAeval acompanha o resultado; trocar o executável invalida o uso do custo armazenado. O custo ajuda a escolher fontes para C e nunca constitui poda ou certificado de sucesso. As chamadas adicionais são contabilizadas separadamente do orçamento MFE.

## Persistência e compatibilidade

O checkpoint v2 contém o cursor, os contadores exatos, as ordens dos frames, o melhor candidato de B e os ticks de cooperação. O leitor novo aceita v1; um binário antigo rejeita v2, evitando salvar novamente um estado sem seu cursor. Não se deve continuar um estado v2 com `--research` sem `--systematic`.

Na migração de v1 não há prova de cobertura a reaproveitar: B começa em zero. Somente diferenças nos arrays de domínios propagados são admitidas nessa migração, porque v1 salvava domínios estreitados pela heurística anterior. O restante do contexto deve coincidir, e cada sequência importada é revalidada contra as restrições atuais. Nenhuma poda antiga vira prova de B.

`ESTADO.evidence/` contém um manifesto de contexto exato e um registro físico por sequência. O nome usa codificação injetiva de dois bits por nucleotídeo, com diretórios particionados; hashes não decidem identidade de sequência. O registro conserva diagnóstico rico e contexto completo. O checkpoint pequeno de B não precisa listar todas as folhas.

Gravações usam temporário, fsync, rename e fsync do diretório, inclusive dos novos diretórios intermediários. A evidência é gravada antes de avançar o cursor. Uma interrupção entre essas operações permite reencontrar a evidência sem refazer RNAfold. SIGKILL entre a chamada física e a gravação durável ainda pode exigir repetir uma chamada incerta; ela continua pendente e é cobrada novamente, nunca assumida como negativa.

Mantenha checkpoint e diretório `.evidence` juntos ao copiar uma pesquisa. Um resultado inacessível ou corrompido interrompe a pesquisa com diagnóstico; não fecha a folha. Há trava exclusiva por estado. O orçamento `--systematic-disk-budget` limita bytes escritos na execução, e `--research-max-state` limita cada arquivo/checkpoint; o total acumulado cresce entre sessões de forma explícita. O usuário controla esse crescimento concedendo novas parcelas de armazenamento. RSS é guarda de admissão com reserva, não limite rígido do SO. Estados e evidências não são templates GLB.

## Testes reproduzíveis

```bash
RNAFOLD_BIN=/home/samuelm/.local/bin/RNAfold \
RNAEVAL_BIN=/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval make test
```

Os sete executáveis C e as três suítes de processo passaram. Além das regressões anteriores de componentes, fronteiras, GLB, locks, quotas e reparo:

- `test_systematic.c` compara os conjuntos completos de folhas contra um oráculo independente que enumera 4^N em 350 fixtures com domínios, locks, pares orientados, quotas de bases/pares e mutações. Interrompe a cada 1–7 nós, muda sugestões de ordenação e restaura o cursor repetidamente. Verifica ausência de perda e duplicação, além da partição.
- Um caso de 512 posições valida o número decimal exato de 4^512. Com quota G=512 há exatamente uma folha: o CSP fecha o resto do espaço gigantesco por podas necessárias.
- `integration_systematic.py` usa predicado físico artificial definido independentemente: 64 sequências possíveis com uma única solução rara, ou 48 sem solução. Compara conjuntos via `itertools`, testa arquivo RAM de quatro candidatos, especialista/campeão fora da RAM, compartilhamento A/B/C, ordem contínua 12 versus 5+7 e retomadas com orçamentos distintos.
- Testa regras desconhecidas, erro físico e repetição, diferença energética zero com estrutura errada, disco esgotado antes do fold, evidência durável com cursor anterior, corrupção com checksum recalculado, wrap de contador operacional e SIGTERM com timeout físico ilimitado.
- A regressão anterior de pesquisa testa 16 versus 7+9 folds, contexto físico alterado, corrupção, escritor concorrente, SIGTERM e incerteza de SIGKILL.

ASan e UBSan foram executados no oráculo C de 350 fixtures e na integração nova completa, incluindo os três motores. O executor reproduzível é `python3 tests/run_sanitizers.py --log /tmp/galantic-sanitizers.log`; ele também cobre a unidade de recombinação e reparo estrutural. Compilação: C11, `-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie`; UBSan interrompe no primeiro erro. `ASAN_OPTIONS=detect_leaks=0` desativa LeakSanitizer neste ambiente; não se declara teste de vazamentos. A suíte sob ASan recebe 512 MiB de orçamento de RSS para acomodar a instrumentação. Nenhum erro de execução dos sanitizadores foi observado.

## Experimentos físicos e benchmark controlado

Os resultados e os hashes ficam em `local-data/results/systematic-search/summary.json`; o executor reproduzível é `tests/benchmark_systematic.py`. Use diretório de saída novo em cada repetição, pois o script recusa misturar estados de ensaios diferentes:

```bash
python3 tests/benchmark_systematic.py --folds 64 \
  --output local-data/results/systematic-search-repeticao
```

O ponto de partida é o checkpoint efetivamente existente, não seu relatório histórico mais antigo: 4.096 folds bem-sucedidos, 4.096 candidatos e F1 0,7692307692 (45 TP, 2 FP, 25 FN). Seu SHA256 antes e depois permanece `bd414dde530a86dea720e8826f76f9025f38f7d18727c32ebe8253bce6a201cb`. Cada variante recebe uma cópia desse arquivo e 64 chamadas MFE novas. O arquivo original nunca é passado ao solver.

As variantes são pesquisa preservada, cooperação A/B/C, B isolado, cooperação com 16 chamadas adicionais de RNAeval e duas ablações com predominância de A ou C. Nas ablações, `share=1000000` conserva o primeiro passo de B e dedica os demais passos às estratégias selecionadas; a distribuição efetiva de chamadas é registrada, em vez de chamar essas variantes de motores puros. Seed=1, fronteira 128, pacote 4, CSP local 50.000 nós, 512 MiB de memória e arquivo máximo; B recebe até 100.000 nós por execução. São execuções determinísticas de um único checkpoint, sem isolamento de CPU e sem alegação de significância estatística. A métrica de memória é `ru_maxrss`, um limite superior do processo que pode incluir o pico herdado do lançador antes de exec; os ensaios pequenos recebem também 512 MiB para essa guarda conservadora. O ensaio 32+32 confere conjunto avaliado e cursor contra a execução cooperativa contínua de 64 folds.

O script audita independentemente cada sequência no arquivo e no diário: domínios, locks, pares orientados, quotas, mutações e TP/FP/FN/F1. Reexecuta RNAfold no campeão de cada variante; essas auditorias são chamadas adicionais explicitamente separadas. Compara também o candidato e todo o histórico físico do caminho legado antes/depois num fixture sob o mesmo orçamento.

Além do puzzle difícil, o mesmo executor faz dois experimentos com RNAfold real: enumeração completa dos 96 RNAs canônicos de um hairpin impossível de comprimento quatro e busca de um hairpin solucionável com quotas. O primeiro valida uma conclusão física UNSAT em espaço completo; o segundo exige igualdade exata do alvo.

Todas as variantes consumiram **64 MFE novos**, chegando ao total lógico de 4.160. Em todas, o campeão permaneceu com **F1 0,7692307692, TP=45, FP=2, FN=25, nove hastes completas e 17 componentes corretos**. Nenhuma produziu solução exata nem melhoria estrita de F1. O tempo por melhoria de F1 fica indefinido (`null`), pois não houve melhoria.

| Variante | MFE A / B / C | Estruturas previstas distintas entre os 64 novos RNAs | Tempo (s) | RSS máximo (MiB) | Evidência nova (KiB) |
|---|---:|---:|---:|---:|---:|
| Pesquisa preservada | 29 / 0 / 35 | 55 | 56.01 | 355.07 | 0.00 |
| A/B/C cooperativo | 15 / 36 / 13 | 44 | 101.91 | 358.79 | 424.62 |
| B isolado | 0 / 64 / 0 | 29 | 99.82 | 361.71 | 459.29 |
| A/B/C + energia do alvo | 15 / 36 / 13 | 44 | 101.81 | 359.90 | 425.82 |
| Predominância de A | 63 / 1 / 0 | 60 | 104.73 | 358.05 | 381.31 |
| Predominância de C | 0 / 1 / 63 | 55 | 101.87 | 358.07 | 381.44 |

Os arquivos de checkpoint ficaram próximos de 15–16 MiB; o JSON contém os bytes exatos de cada arquivo, além do custo do diário. A persistência por avaliação e a manutenção da partição custaram tempo: a cooperação levou cerca de 102 s contra 56 s da pesquisa preservada neste ensaio. **Não foi demonstrado ganho de eficiência ou F1.** A menor diversidade física imediata de B também aparece na tabela: ele explora vizinhanças ordenadas com cobertura assegurada, sem prometer maior diversidade por pequeno orçamento.

A cobertura nova de B foi de 36 folhas no cooperativo, 64 no isolado e uma nas ablações lideradas por A/C. O cooperativo visitou 245 nós e podou 70 cilindros; B isolado visitou 301 e podou 88. O produto inicial contém exatamente `61377194391936719146729308845055945881801103936843462851874934559122958499433305587318784` atribuições. O fechamento certificado do cooperativo foi `2513754807569309071098648982770196938522786`, aproximadamente 4,10 × 10^-47 do produto. Portanto, **a exploração de 5701158 permanece parcial**, mesmo com volumes simbolicamente grandes descartados. `coverage_complete` e `supported_domain_coverage_complete` são falsos; o estado do novo solver é `UNSUPPORTED` pelas regras pendentes.

Cada variante avaliou 64 sequências novas distintas: não houve duplicação das novas chamadas físicas. Há repetição de propostas baratas, registrada separadamente:

| Variante | Duplicatas de propostas reutilizadas | Proporção entre admissões propostas, incluindo B | Doações reutilizadas em propostas | Descendentes estruturais que recuperaram algum par ausente do pai | Descendentes que removeram algum contato concorrente do pai |
|---|---:|---:|---:|---:|---:|
| Pesquisa preservada | 703 | 91.54% | 3 | 12 | 31 |
| A/B/C cooperativo | 322 | 83.20% | 1 | 8 | 11 |
| B isolado | 0 | 0.00% | 0 | 0 | 0 |
| A/B/C + energia do alvo | 322 | 83.20% | 1 | 8 | 11 |
| Predominância de A | 2010 | 96.77% | 0 | 0 | 0 |
| Predominância de C | 184 | 73.90% | 45 | 28 | 55 |

“Recuperar” nessa tabela significa que o RNA completo avaliado tem pelo menos um par-alvo ausente no pai. Pode perder outros pares; “remover contato” também pode introduzir contatos novos. Esses contadores demonstram alteração local validada e reaproveitamento, sem provar melhoria global. Das recombinações novas avaliadas, uma na pesquisa preservada recuperou par ausente no pai; nas outras variantes essa contagem foi zero. A ablação liderada por C reutilizou 45 contribuições em propostas e avaliou duas recombinações distintas, com zero melhoria do campeão. Não se equiparam tentativas de recombinação a transplantes fisicamente bem-sucedidos.

As 16 chamadas adicionais de RNAeval produziram oito comparações válidas, com diferença alvo–concorrente entre 19,8 e 44,7 kcal/mol. O conjunto de sequências avaliado foi idêntico ao cooperativo sem esse custo. **Neste orçamento não se demonstrou benefício desse sinal energético.** A implementação e seu uso restrito como preferência estão testados; sua utilidade geral continua hipótese experimental.

A retomada **32+32** preservou exatamente o conjunto avaliado e o cursor da execução cooperativa de 64, com F1 0,76923 nas duas fases. O caminho legado preservou candidato e histórico físico completos no teste antes/depois.

Com RNAfold real, `real-impossible-report.json` esgotou os **96** RNAs admissíveis do alvo `(..)` e retornou **UNSAT_LOCAL**, com cobertura completa suportada. `real-solved-report.json` encontrou `GGGGAAAACCCC` com alvo `((((....))))`, quotas satisfeitas e **SOLVED_LOCAL em um fold**. A sequência foi verificada novamente de forma independente.

Contabilização adicional: seis variantes × 64 = 384 MFE, continuação de controle 32+32 = 64, casos físicos pequenos = 97, regressão legado antes/depois = 4 e auditorias finais de todas as invocações = 16, totalizando **565 chamadas MFE de benchmark**. As auditorias da última invocação são sete das 16 e constam em `audit-folds.jsonl`; RNAeval acrescentou 16 chamadas, separadas. Testes de regressão e sanitizadores são execuções próprias e não integram esse orçamento de benchmark.

Uma primeira execução do caso físico pequeno parou com zero folds pela guarda de RSS padrão de 128 MiB, devido ao pico herdado do lançador Python já carregado com os arquivos grandes. Seu estado ficou INCOMPLETE e foi retomado com 512 MiB, completando as 96 avaliações. Os relatórios já medidos das variantes foram conservados e auditados com `--reuse-measured`, sem repetir os respectivos 64 folds. As repetições de auditoria foram contabilizadas. Essa observação explica a guarda conservadora e não altera o modelo físico ou a enumeração.

Para repetir o benchmark completo a partir do checkpoint de pesquisa preservado,
use um diretório de saída novo:

```bash
python3 tests/benchmark_systematic.py --output /tmp/galantic-systematic-search
```

Os estados derivados de execuções anteriores foram removidos da cópia enxuta; o
checkpoint de origem permanece em
`5701158.state.json`. O
benchmark cria cópias para cada variante e conserva os limites e o contexto.

### Histórico 0,7563 versus 0,5755

A análise fatorial preservada em `PERSISTENT_RESEARCH.md` e `local-data/results/persistent-research/summary.json` reproduziu os dois valores no v4 com 576 MFE, distinguindo o uso de RNAeval local na ordenação:

| RNAeval local | Ensemble | F1 | TP / FP / FN | MFE | Chamadas ensemble adicionais |
|---:|---|---:|---|---:|---:|
| 0 | não | 0,7563 | 45 / 4 / 25 | 576 | 0 |
| 0 | sim | 0,7563 | 45 / 4 / 25 | 576 | 66 |
| 128 | não | 0,5755 | 40 / 29 / 30 | 576 | 0 |
| 128 | sim | 0,5755 | 40 / 29 / 30 | 576 | 66 |

Nesse experimento, a ordenação por energia local mudou a trajetória da fronteira limitada; ensemble não explica a diferença observada. A energia local dos componentes desse v4 também não é a energia do alvo inteiro introduzida opcionalmente em C. Os 4.096 folds do checkpoint atual não podem ser comparados aos 576 históricos como ganho sob orçamento igual. O benchmark novo compara incrementos iguais a partir do mesmo conhecimento anterior.

## Uso e retomada

```bash
./build/galantic-solve local-data/puzzles/puzzle-5701158.json --library data/galantic.glb \
  --systematic --research-state pesquisa-nova.json \
  --research-rnafold /home/samuelm/.local/bin/RNAfold \
  --candidate-limit 128 --research-seed 1 --max-folds 64 \
  --systematic-nodes 100000 --research-max-steps 2000 \
  --research-memory 512MiB --research-max-state 512MiB
```

Repita com o mesmo estado para conceder mais 64 folds e 100.000 nós. O relatório inclui `resume_argv` e `resume_command` completos. `--candidate-limit` limita a fronteira heurística de A/C; `--max-folds`, `--systematic-nodes` e `--research-max-steps` são parcelas da execução. Esgotá-los conserva trabalho pendente. `--systematic-only` isola B; `--systematic-enumerate` continua mesmo após achar uma solução local para testes de cobertura. `--systematic-share N` deve ser positivo e mantém participação de B.

Um timeout físico fixo pode impedir indefinidamente a decisão de uma folha. `--fold-timeout 0` permite aguardar sem limite por chamada no modo sistemático, continuando interruptível por sinais. Orçamento finito ou oracle que falha para sempre não oferece garantia de decisão; o resultado continua pendente. Esta limitação é registrada, não mascarada com UNSAT.

## Limites e conclusões que os dados permitem

A contribuição demonstrada é a cobertura finita retomável, independente dos limites da heurística, e a integração com conhecimento existente. Isso não promete velocidade prática para esgotar espaços astronômicos. O arquivo físico por sequência e a serialização do arquivo de candidatos a cada avaliação têm custo de armazenamento e tempo; otimizar esse custo sem comprometer a durabilidade é trabalho futuro.

A/C ainda usam políticas limitadas e podem pausar quando seus arquivos enchem; B mantém a retaguarda. O compartilhamento de especialistas fora do arquivo RAM é limitado ao campeão persistido de B e a consultas exatas no diário, sem índice global ilimitado de especialistas. Isso limita aceleração, não cobertura. Os custos de evidência, energia opcional e auditorias devem ser contabilizados separadamente.

Não foram implementados pseudonós, SHAPE, scripts arbitrários do Eterna, validador oficial ou prova formal automatizada. Nenhuma submissão externa foi realizada. A garantia matemática demonstrada refere-se exclusivamente à enumeração do domínio local descrito, com podas necessárias e resposta determinística confiável do modelo físico. Um F1 elevado, componentes completos ou montagem inteira não encerram um puzzle com regras pendentes.

## Interferência e reparo conjunto de hastes

A análise de 4.160 sequências avaliadas no puzzle 5701158 está em `stem-interference.md`, com distâncias Hamming do campeão, substituições exatas, perdas concorrentes e matriz direcionada. Os mínimos são limites observados na amostra, não mínimos globais. Frequências pequenas não justificam dizer que uma haste sempre destrói outra.

O Motor C usa a matriz somente para priorizar grupos de duas ou três hastes ausentes. Em cada grupo, consulta especialistas físicos para semear os segmentos de haste e loop, executa o reparo CSP com as quotas e domínios globais e só então envia a sequência inteira ao RNAfold. Os identificadores do grupo são persistidos nos candidatos. O Motor B mantém a mesma enumeração, podas necessárias e cursor: a prioridade empírica de C não elimina ramos de B.

Dois ensaios de 64 folds MFE novos partiram de cópias do checkpoint preservado de 4.096 folds. O primeiro não recuperou nenhuma haste ausente; quatro das nove sequências de grupo novas avaliadas perderam de três a seis hastes completas. Isso motivou usar especialistas como doadores no reparo conjunto. No segundo, cinco candidatos novos de grupo foram avaliados e nenhum recuperou as hastes ausentes; quatro perderam hastes completas e o melhor candidato de grupo teve F1 0,7438. O terceiro pôs pares antes de trincas; oito candidatos novos de grupo foram avaliados, nenhum recuperou haste ausente e cinco perderam alguma haste correta. O campeão continuou em 0,7692. Sequências antigas deduplicadas receberam anotações de grupo sem novo fold e não contam como êxito desses ensaios. Os ensaios `v2`, `v3 com doadores` e `v4 com pares priorizados`, a matriz e as mudanças estão documentados juntos; não há ganho de F1 nem de cobertura demonstrado.

O teste unitário cria três especialistas de haste, combina suas duas fitas pelo Motor C e valida a sequência recombinada com o CSP. `python3 tests/analyze_stem_interference.py` gera uma matriz JSON a partir do checkpoint local; `python3 tests/benchmark_stem_groups.py --output DIRETORIO` executa 64 folds a partir de uma cópia do checkpoint, e `--summarize-only` atualiza o relatório de um ensaio existente sem dobrar novamente.

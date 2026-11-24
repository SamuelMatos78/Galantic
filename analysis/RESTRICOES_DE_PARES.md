# Restrições quantitativas de pares — 15/11/2026

O motor agora aplica as cotas de pares durante propagação, instanciação de hastes, composição, reparo e validação final. A fábrica e o formato GLB v1 não mudaram: os limites pertencem ao puzzle e restringem a instanciação dos templates existentes.

## Semântica investigada

A fonte técnica é o bundle local `eterna-local/main.cec8f11d0604bd505198.js`. As classes de mínimo comparam `currentPairs >= minPairs`, e as de máximo comparam `currentPairs <= maxPairs`. Seus nomes serializados são:

| Nome Eterna | Operador inclusivo | Categoria sem orientação |
|---|---|---|
| `AU` | >= | AU + UA |
| `GU` | >= | GU + UG |
| `GC` | <= | GC + CG |
| `AUMAX` | <= | AU + UA |
| `GUMAX` | <= | GU + UG |
| `GCMIN` | >= | GC + CG |

Em particular, `GC,5` permite **qualquer quantidade até cinco**, e `GU,1` permite **uma ou mais**. Não foram introduzidos aliases presumidos como `MAXGC` ou igualdade implícita. As strings Eterna e o array local `{name,args:[inteiro],hard:true}` usam os mesmos nomes.

Pontos de referência no bundle (offsets de caracteres Python, zero-based, desta captura): `numGUPairs` 407120, `numGCPairs` 407397, `numUAPairs` 407678, classe de máximo e `GC` ao redor de 1554359, classe de mínimo e `AU` ao redor de 1570859. Os contadores originais também aceitam as duas orientações e só contam quando o parceiro tem índice maior.

O Eterna calcula essas métricas sobre `getPairs` do estado dobrado (`setBasics`, por volta de 1045210). Conforme o contrato local, o Galantic constrói usando **pares do alvo**. Quando o dobramento coincide exatamente com o alvo, as duas estruturas têm as mesmas posições de pares; não se presume paridade geral com o folder do Eterna. Um candidato com conflito físico continua sendo apenas candidato, mesmo que suas cotas sobre o alvo estejam satisfeitas.

## Implementação

`Puzzle` retém mínimos/máximos agregados de AU/GU/GC e domínios iniciais de pares. Restrições repetidas intersectam limites: o maior mínimo e o menor máximo. Na ausência de limite explícito, mínimo é zero e o teto natural é o número de pares-alvo.

`Domains.pairs[left]` armazena seis bits na ordem já usada pela biblioteca: **GC, CG, AU, UA, GU, UG**. Os bits ficam apenas nos índices esquerdos de pares-alvo. Locks e domínios de bases filtram essas combinações. É necessário conservar a relação completa: remover GU/UG de `{AU,UA,GC,CG,GU,UG}` ainda deixa todas as quatro bases possíveis em cada projeção individual. Apenas bitmasks de bases perderiam essa restrição.

A propagação agrupa as opções por categoria AU/GU/GC. Uma circulação com limites inferiores/superiores dá uma unidade de capacidade a cada par-alvo e testa a viabilidade exata das cotas no domínio atual. Testes de suporte de cada categoria removem alternativas impossíveis. O mesmo fluxo de atribuição já usado para bases foi reutilizado; não há enumeração de sequências no construtor.

Cada escolha de par durante a instanciação de uma haste recebe os domínios propagados, tenta a preferência do template e verifica novamente a capacidade residual. Assim, uma escolha GC que gastaria capacidade necessária a AU/GU é rejeitada imediatamente. Os domínios de pares são projetados de volta para as bases, e os propagadores existentes de composição e mutação continuam até o ponto fixo.

O fluxo de cotas de pares é exato para suas próprias categorias/domínios. A interseção de todas as condições de composição, mutação e pares permanece conservadora como no motor anterior; passar em cada relaxação não constitui prova de viabilidade conjunta. Toda sequência completa é verificada novamente antes de RNAfold e antes de receber status final.

## Contagem e estados parciais

`target_pair_counts` percorre `Structure.partner` somente quando `partner[i] > i`. Não percorre interfaces nem soma pares de pais/filhos. Regiões desemparelhadas e contatos complementares fora do alvo não entram nas cotas.

As construções parciais guardam `pair_counts[AU,GU,GC]`. Elas são atualizadas após escolhas bem-sucedidas e recalculadas após composição/substituição de componentes. Quando há cotas de pares, os estratos da fronteira incluem composição de bases **e composição de pares**; a dominância não atravessa contagens de pares diferentes. A deduplicação exige sequência parcial e contagens idênticas. Fronteiras finitas ainda podem descartar estratos quando ficam sem espaço; esses descartes continuam explicitamente aproximados, nunca equivalência.

Sem cotas de pares, as contagens continuam disponíveis no estado/relatório, mas não criam estratos adicionais desnecessários; isso preserva a política anterior para puzzles que não dependem dessas cotas.

`constraints_complete` reconta diretamente a sequência sobre os pares-alvo, sem confiar nas contagens armazenadas pelo montador. Essa mesma verificação protege todas as propostas de reparo. Não foi acrescentado pós-processamento de bases para ajustar cotas, nem foi necessário reparo no caso real.

## JSON

- `target_pair_constraints`: mínimos, máximos efetivos, contagem observada e satisfação para cada categoria.
- `constraints`: limite original, operador `>=`/`<=`, categoria, escopo da contagem e `SATISFIED`/`VIOLATED`/`INDETERMINATE`/`UNSUPPORTED` por restrição.
- `propagated_target_pair_domains`: índices originais e opções orientadas sobreviventes antes da montagem.
- `target_pair_total`: número de pares-alvo, sem duplicações por componentes.
- `validation_history[].target_pair_counts`: recontagem de cada candidato submetido à verificação física.
- `pair_flow_tests`, `pair_residual_rejections`, `pair_options_removed`: testes de capacidade e remoções reais, acumulados em todas as tentativas, como os demais contadores.

## SHAPE, type e rscript

**Continuam sem suporte funcional adicional.**

`SHAPE` não é dado experimental SHAPE nem uma cota numérica de forma nesse payload. A classe serializa `stateIndex` e compara `targetAlignedNaturalPairs` com `targetPairs`, considerando máscaras de restrição estrutural e alinhamento de oligos. `SHAPE,0` seleciona o estado zero. A comparação simples dot-bracket já feita pelo Galantic fornece evidência local de correspondência para este caso, mas não implementa o contrato completo dessa classe: a linha permanece `UNSUPPORTED`.

Há dois campos `type` distintos: o tipo de puzzle `Progression` é uma classificação do cliente; `objective[0].type="single"` participa da seleção do caminho de folding. O cliente também possui caminhos `pseudoknot`, `aptamer` e outros. O parser conserva o metadado do objetivo como recurso não suportado, em vez de declará-lo implementado por reconhecer seu nome. O relatório agora distingue `puzzle_type` e `objective_type`; a entrada `type` em `unsupported_features` refere-se ao metadado do objetivo.

`rscript` é um script tutorial com comandos de interface, realces, caixas de texto e espera por ações. O Galantic não tem interpretador validado para essa linguagem. O script não é executado nem presumido satisfeito. Portanto, mesmo com todas as cotas de pares e o alvo físico satisfeitos, `complete_solution` permanece falso.

## Testes e evidência

`make test` executa a suíte anterior e `tests/test_pairs.c`, incluindo as seis orientações, limites inclusivos mínimos/máximos, GC abaixo do teto, GU acima do mínimo, limites impossíveis, pares fixos, preservação da relação de seis bits, contagem em componentes aninhados, contagens diferentes com a mesma composição de bases, deduplicação e detecção independente de violação final.

Três mil instâncias pequenas de domínios de pares/cotas são confrontadas com enumeração exata das opções orientadas, verificando tanto viabilidade quanto todas as opções sobreviventes. Os testes de integração exercitam os seis nomes nativos, impossibilidade por capacidade compartilhada, locks, mutações, contagens combinadas no fixture `pair_quotas_nested.json`, montagem admissível com `--no-fold` e regressão física dos puzzles 11098074 e 11098075.

Execução local (os backends podem não estar no PATH desta sessão):

```bash
RNAFOLD_BIN=/home/samuelm/.local/bin/RNAfold \
RNAEVAL_BIN=/home/samuelm/build-viennarna/ViennaRNA/src/bin/RNAeval \
make test benchmark
```

O resultado real é `CGAUGGCAAAAAGCUAUCG` → `(((((((.....)))))))`, com **AU=2, GU=1, GC=4**. Todos os locks foram preservados, os sete pares são corretos, não há pares ausentes/indesejados e não houve reparo. RNAfold 2.8.0 confirmou o alvo em uma chamada, energia MFE -8,20 kcal/mol; RNAeval foi usado separadamente para custos locais e energia do alvo.

Os tempos medidos e contadores completos foram preservados localmente em `local-data/results/root-reports/report-11098075.json` e `local-data/results/real-11098075.json`. As pendências são a restrição `SHAPE` e os recursos `type` do objetivo e `rscript`. Não há declaração de aceitação ou paridade com o Eterna.

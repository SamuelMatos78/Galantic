# Evolução compatível da GLB — famílias locais e construção CSP

## Resultado e limites

A biblioteca continua **GLB v1, 306 registros, 5.024 bytes**, sem sequências de
puzzles armazenadas. Há famílias paramétricas novas em memória, fallback local
com retrocesso, respeito às quotas globais e reutilização de instanciações
preservando sua ordem de inserção na fronteira.

O ganho demonstrado é de **cobertura**: na bateria de oito casos menores, a
construção passa de 7/8 para 8/8 e os alvos físicos exatos de 6/8 para 7/8. Com
biblioteca vazia, quatro casos físicos passam de nenhuma construção para quatro
alvos exatos. A expansão não demonstra ganho geral de F1: em 5701158, sob 576
folds, v4 e `fallback` obtêm **0,5755**, e `expanded` obtém **0,5185**. Nenhum modo
resolve esse puzzle. O resultado negativo faz parte da entrega e não motivou
ajustes específicos ao puzzle.

## Investigação inicial da capacidade v1

O arquivo usa cabeçalho de 128 bytes, registros de 16 bytes e índices por tipo.
O cabeçalho admite contagem u32, mas os invariantes do leitor são mais restritos:

- STEM: três políticas × seis sementes = 18 descritores;
- seis outros tipos persistentes: duas políticas × 24 permutações = 288;
- ROOT não possui descritor;
- domínios persistentes fixos em 15/63, interface 1, comprimentos canônicos;
- o leitor limita buckets a 18/48 registros e o total a 400; o catálogo válido
  efetivo contém **306**, e já estava completo.

Por isso, reservar 128 ou 512 MiB não cria diversidade adicional. Acrescentar
novos códigos de política, máscaras persistentes diferentes ou outro significado
para IDs violaria a validação do leitor existente. A alternativa compatível é
ampliar a **instanciação paramétrica**, sem ampliar o catálogo equivalente.

A fábrica e o leitor conservam o layout, o CRC, os IDs e os significados
anteriores. A única alteração na escrita protege a cópia de zero registros
quando o vetor é NULL. O SHA-256 de uma reconstrução com orçamento de 16 MiB é
idêntico ao arquivo existente:

`3c02d6452e49066f4b4c79a5a5ad4bd8735f734fd4e42df9d3f83794d06add75`

O executável v4 verificou esse arquivo reconstruído. Os relatórios da fábrica e
do leitor antigo estão em validation.

## Implementação

### Famílias em memória

[src/local_construct.c](../src/local_construct.c) gera no máximo seis propostas
paramétricas distintas por estado de entrada, também limitadas por
`--local-candidates`:

| Componente | Regras novas |
|---|---|
| Hastes | GC nas extremidades e AU no interior; configuração inversa; blocos AU/GU, com orientação alternada |
| Hairpins | Classes GNRA, UNCG e CUUG para quatro posições; extremidades e interior dependentes da posição para outros comprimentos |
| Bulges e loops internos | Ordens dependentes dos segmentos contínuos separados por hastes-filhas e da posição no segmento |
| Junções e região externa | Mesmas regras por segmento; preferência de bases próximas a interfaces que evitem complementar um endpoint vizinho já atribuído |

Essas regras não declaram estabilidade energética. GNRA e UNCG representam
classes com posições variáveis; seus domínios são intersectados com os do
puzzle. Os fechamentos canônicos orientados continuam sendo os das interfaces
existentes. Não há novo modelo geométrico, pseudonós ou suporte a outra notação.

As propostas paramétricas são comparadas com **todas** as saídas das regras
persistentes para a mesma entrada, inclusive saídas já expulsas da fronteira.
Só sequências efetivamente diferentes são acrescentadas. Comparações usam as
bases das posições próprias; as posições externas são idênticas por definição
da entrada. Até 4 MiB de strings exatas evitam reconstruções; quando esse scratch
não cabe, a comparação reconstrói as regras necessárias. Não se elimina
candidato por hash aproximado. No 5701158, a montagem mede 8.748 propostas
paramétricas, das quais **3.118 equivalentes são ignoradas** e **5.630 novas** são
encaminhadas à fronteira. Esses números não significam 5.630 candidatos finais
nem garantia de melhor F1.

### Fallback independente dos registros

O fallback é acionado por **estado de entrada**, quando nenhuma regra consultada
consegue instanciar a peça. Isso inclui bucket vazio e bucket não vazio com todas
as construções gulosas rejeitadas. A [GLB vazia válida](BIBLIOTECA_GLB.md) de 128
bytes basta para executar o caminho; o contrato `--library` permanece obrigatório.

As variáveis são pares-alvo com seis valores orientados ou posições próprias
desemparelhadas com quatro valores. A busca escolhe primeiro o menor domínio,
atribui a variável e chama `construction_domains` sobre **todo o puzzle parcial**.
Ela reutiliza as restrições existentes de bases, mutações, pareamento e quotas
de AU/GU/GC. Posições de vizinhos atribuídos ficam fixas; posições externas ainda
livres reservam sua capacidade nas verificações residuais. Uma ponta já fixa de
um par também é preservada.

Há retrocesso após falhas e escalonamentos determinísticos diferentes entre
saídas. Não se considera que a primeira solução local seja energeticamente
suficiente. As propostas passam pelos mesmos custos locais, fronteira, ordenação
física e RNAfold do solver. O reparo também pode construir uma substituição local
sem templates, inclusive quando o limite da fronteira é um.

O limite padrão é **4.096 nós CSP por entrada**, compartilhado entre tentativas,
e **oito propostas**. O orçamento é repartido para que uma família inicialmente
inviável não consuma todo o trabalho. O caminho genérico reserva profundidade
suficiente para entradas longas dentro do orçamento; há teste até 512 posições.
Esgotamento é `BOUNDED_CONSTRUCTION_EXHAUSTED`, nunca prova de impossibilidade.
As verificações globais são conservadoras sobre posições ainda livres: validade
local não prova que todo estado parcial poderá ser completado depois da poda.

### Ordem, equivalência e fronteira

[src/components.c](../src/components.c) compara a **ordem completa** das
alternativas permitidas pelas máscaras do puzzle. Domínios de uma composição
só podem estreitar essas máscaras; assim, regras iguais nessa projeção continuam
iguais em estados futuros. Não basta comparar a primeira opção, contagens ou
par de fechamento.

[src/assembler.c](../src/assembler.c) reutiliza o resultado antes de energia,
mas repete **cada inserção legada na ordem original**, inclusive aliases de uma
sequência anteriormente expulsa. O cache opcional tem até 4 MiB de scratch;
quando não cabe, executa o caminho sem memoização. O ID da regra correspondente
é restaurado em cada repetição. Falhas equivalentes também são reutilizadas.
As propostas novas aparecem depois do fluxo legado de cada componente.

O comparador de validação física, a ordenação de conflitos, a ordem de combinação
dos filhos e as regras Pareto de `frontier_add` não foram alterados. Acrescentar
propostas novas pode mudar quais candidatos cabem na fronteira e seu resultado
físico. `--glb-mode legacy` é a opção de reprodução da seleção anterior;
`--glb-mode fallback` acrescenta apenas a recuperação de estados sem
instanciação. Mesmo um puzzle que já construía alguma solução pode ter outros
estados de entrada recuperados por fallback.

Proveniência local usa `construction_method` e `local_family`, separadamente de
`selected_template`; nenhum ID persistente fictício é criado. Toda informação é
efêmera ao processo e depende do estado completo. Não se reutiliza energia fora
do contexto físico existente nem se persiste solução completa de puzzle.

## Testes

`make test` passa com os testes anteriores e as extensões seguintes:

- novas sequências de haste, hairpin, loop interno e junção, comparadas com todas
  as saídas legadas para a mesma entrada;
- exemplo de falha de todas as 18 políticas de haste, recuperado por retrocesso,
  preservando relações orientadas, composição, mutações e limites de pares;
- fixture JSON [local_csp_coupled](../fixtures/local_csp_coupled.json): biblioteca
  completa, nenhuma lacuna de bucket e esgotamento legado; fallback satisfaz
  todas as quotas e alcança o alvo em RNAfold;
- igualdade byte a byte das construções retidas, na mesma ordem, com cache ligado
  e desligado, em três modos e limites de fronteira 1, 4, 16 e 32; igualdade de
  duplicatas, descartes e chamadas de energia, incluindo um contexto RNAeval;
- máscaras que proíbem GC, composição de peças aninhadas com GLB vazia,
  preservação de ponta fixa e construção no limite de 512 posições;
- orçamento local de um nó termina sem afirmar impossibilidade e sem RNAfold;
- engine double determinístico rejeita a primeira construção e aceita outra,
  inclusive com fronteira de tamanho um e reparo; esse teste verifica o fluxo,
  e não substitui as validações físicas reais;
- corrupção, CRC, orçamento, atualização e round-trip da biblioteca, mantidos;
- regressões 11098074, 11098075 e 5701158, locks, limites GC e processos físicos.

AddressSanitizer e UndefinedBehaviorSanitizer passam no teste local. A detecção
de leaks foi desativada nessa execução: LeakSanitizer não funciona sob o ptrace
do ambiente. Não se alega uma verificação de leaks por essa ferramenta.
Logs em validation.

## Protocolo controlado

[tests/benchmark_glb.py](../tests/benchmark_glb.py) recompila o snapshot v4
`analysis/baselines/structural-v1.tar.gz` com os mesmos flags C11/O2 e compara
`v4`, `legacy`, `fallback` e `expanded`. Usa a mesma máquina, fixture, GLB e
limites em cada linha. A execução contém **35 linhas de comparação e 308
processos de solver**. As montagens menores têm três repetições com alternância
de executáveis; casos físicos e o puzzle longo têm uma execução por modo.

- RNAfold: RNAfold 2.8.0, 37 °C, dangles 2 e parâmetros instalados.
- Biblioteca completa: 306 regras / 5.024 bytes; esparsa: sete regras / 240 bytes;
  vazia: zero regras / 128 bytes, todas verificáveis pelo leitor antigo.
- Casos menores: fronteira 32, até 64 folds MFE e 128 RNAeval locais.
- 5701158: fronteira 128, 64 folds iniciais + 512 físicos, beam físico 4,
  `--conflict-mode exclusion`, mesmos limites locais.
- **Ensemble desativado nos quatro modos**: todas as avaliações de sequência por
  RNAfold da busca cabem no teto declarado; probes `--version` não são folds.
  O solver para normalmente após um alvo exato, portanto uso efetivo pode ser
  menor que o mesmo teto.
- Cada sequência física selecionada recebe uma auditoria independente de MFE,
  contabilizada separadamente, com os mesmos argumentos. Na comparação longa,
  cada modo usa 576 folds de busca e um fold de auditoria.
- Composição, locks, domínios, pares-alvo e limites são recontados
  independentemente. A biblioteca não é modificada pelo solver.

O script exige igualdade da sequência final e de **toda a ordem de sequências
validadas** entre v4 e `legacy`. O resumo contém hashes do arquivo, fontes e
executáveis, opções, tempos, RSS e resultados completos em
summary.json. Tempos são de parede, sem
isolamento de CPU; as execuções físicas únicas não sustentam inferências de
significância estatística nem promessas de velocidade.

```bash
make
RNAEVAL_BIN=/caminho/RNAeval make test
RNAEVAL_BIN=/caminho/RNAeval python3 tests/benchmark_glb.py
```

`--baseline /caminho/galantic-solve`, `--repeats N`, `--skip-hard`,
`--hard-folds N` e `--output DIRETORIO` permitem reproduzir ou variar o protocolo.

## Cobertura e frequência de fallback

Não se confunde presença de um bucket com sucesso de instanciação. As métricas
abaixo contam pares **componente/estado parcial** na montagem inicial, não todos
os RNAs possíveis. Os totais mudam entre modos porque propostas novas geram
outros estados. Denominadores diferentes não são uma comparação isolada da
mesma população.

| Suíte / modo | Estados com instanciação legada / tentados | Frequência de fallback | Sucessos locais / chamadas |
|---|---:|---:|---:|
| assembly / fallback | 389/415 | 26/415 (6,27%) | 1/26 (3,85%) |
| assembly / expanded | 405/429 | 24/429 (5,59%) | 1/24 (4,17%) |
| assembly-sparse / fallback | 35/36 | 1/36 (2,78%) | 1/1 (100,00%) |
| assembly-sparse / expanded | 333/352 | 19/352 (5,40%) | 3/19 (15,79%) |
| assembly-empty / fallback | 0/303 | 303/303 (100,00%) | 279/303 (92,08%) |
| assembly-empty / expanded | 0/303 | 303/303 (100,00%) | 279/303 (92,08%) |

Com GLB completa e esparsa, a taxa de construção por puzzle passa de **7/8 a
8/8**. Com GLB vazia, passa de **0/5 a 5/5**. Falhas em alguns estados locais são
esperadas: restrições globais podem tornar uma combinação específica inviável,
apesar de outras combinações do mesmo puzzle funcionarem. A taxa baixa de
sucessos locais na suíte completa não deve ser omitida em favor apenas da taxa
final por puzzle.

`template_input_states` e `template_covered_input_states` pertencem à montagem;
`fallback_calls`, `fallback_successes` e `parametric_candidates` no bloco global
incluem reparo. Para frequências de montagem, o benchmark soma o trace inicial.
`parametric_novel_candidates` conta propostas novas encaminhadas na montagem,
e `parametric_equivalent_skipped` as equivalentes ignoradas nessa etapa.
Resultados locais rejeitados por orçamento têm contador próprio.

## Eficiência e custo

Medianas de tempo total em modo `--no-fold`, em milissegundos, biblioteca
completa, três execuções por célula:

| Caso | v4 | legacy | fallback | expanded |
|---|---:|---:|---:|---:|
| components_hairpin | 5,87 | 2,70 | 2,52 | 2,97 |
| components_bulge | 29,11 | 9,20 | 9,50 | 12,87 |
| components_internal | 39,20 | 11,55 | 11,27 | 16,86 |
| components_multiloop | 163,89 | 42,66 | 42,50 | 66,58 |
| components_repair | 8,95 | 6,79 | 6,79 | 9,57 |
| pair_quotas_nested | 323,12 | 272,93 | 292,22 | 375,73 |
| puzzle-11098075 | 7,91 | 3,29 | 3,27 | 4,17 |
| local_csp_coupled | 31,64 | 9,44 | 17,14 | 18,23 |

Há ganho de eficiência na reutilização: por exemplo, o hairpin passa de 450
instanciações para 17, e o multiloop de 3.780 para 338, no caminho `legacy`,
com saídas e inserções preservadas. Essa comparação com v4 inclui o refinamento
anterior de conexões/cache, além da projeção de domínios acrescentada agora;
não se atribui todo o ganho exclusivamente à nova mudança.

Expandir acrescenta trabalho: no multiloop completo há 34 propostas novas e 204
equivalentes suprimidas, e a mediana sobe de 42,66 ms (`legacy`) para 66,58 ms.
Na biblioteca esparsa, esse caso sobe de 2,47 ms (v4) para 33,06 ms (`expanded`),
pois a diversidade de candidatos e combinações também cresce. Maior cobertura
não significa sempre menor custo. O resumo contém RSS, quantidade de nós CSP,
chamadas físicas, aproximações e custos separados de montagem e RNAeval.

No puzzle longo sem fold, os tempos únicos são 16,55 s (v4), 15,70 s (`legacy`),
14,93 s (`fallback`) e 18,29 s (`expanded`). A expansão usa 46.143 nós CSP locais.
São amostras individuais e não uma estimativa robusta de aceleração.

## Qualidade física e F1

Biblioteca completa; cada célula mostra **F1 selecionado / RNAfold de busca**:

| Caso | v4 | fallback | expanded |
|---|---:|---:|---:|
| components_hairpin | 1,0000 / 1 | 1,0000 / 1 | 1,0000 / 1 |
| components_bulge | 1,0000 / 1 | 1,0000 / 1 | 1,0000 / 1 |
| components_internal | 1,0000 / 1 | 1,0000 / 1 | 1,0000 / 1 |
| components_multiloop | 1,0000 / 1 | 1,0000 / 1 | 1,0000 / 2 |
| components_repair | 1,0000 / 1 | 1,0000 / 1 | 1,0000 / 1 |
| pair_quotas_nested | 0,0000 / 64 | 0,0000 / 64 | 0,0000 / 64 |
| puzzle-11098075 | 1,0000 / 1 | 1,0000 / 1 | 1,0000 / 1 |
| local_csp_coupled | sem construção | 1,0000 / 1 | 1,0000 / 1 |

A taxa de alvos exatos passa de **6/8 a 7/8** porque o caso de quotas acopladas
agora é construído e validado. Não se atribui F1 zero a uma ausência de
construção. Nos casos que v4 já resolvia, o F1 final permanece um; o multiloop
expandido exige dois folds em vez de um. O caso `pair_quotas_nested` permanece
com F1 zero apesar da construção válida e de 64 folds. Com GLB vazia, os quatro
casos físicos de componentes passam de nenhuma construção a F1 um, cada qual
com um fold. Energias MFE, energia do alvo e diferença alvo–MFE estão nos JSONs;
energia desconhecida não é convertida em zero.

### 5701158 sob o mesmo teto de RNAfold

| Modo | F1 | Pares certos | Faltantes | Indesejados | Folds de busca | Tempo s | Pico RSS MiB |
|---|---:|---:|---:|---:|---:|---:|---:|
| v4 | 0,5755 | 40 | 30 | 29 | 576 | 36,77 | 21,05 |
| legacy | 0,5755 | 40 | 30 | 29 | 576 | 36,06 | 22,29 |
| fallback | 0,5755 | 40 | 30 | 29 | 576 | 35,99 | 22,01 |
| expanded | 0,5185 | 35 | 35 | 30 | 576 | 35,29 | 25,69 |

Todos os modos chegam à raiz, mantêm **GC ≤ 6** e respeitam as restrições
suportadas. `legacy` e `fallback` reproduzem a mesma seleção física do v4.
`expanded` muda o conjunto retido e **piora F1 em 0,0570**, apesar de aumentar
a diversidade local. Não há reivindicação de ganho físico para esse puzzle.
A diferença de energia alvo–MFE é 31,5 kcal/mol no v4 e 27,5 kcal/mol em
`expanded`; a redução desse gap tampouco se converteu em F1 maior. As energias
são avaliações do contexto instalado, e não aceitação oficial do Eterna.
Não houve fallback na sua montagem inicial: os buckets e as instanciações
existentes já o cobriam. SHAPE e outros metadados não suportados continuam
explicitamente reportados; não houve submissão ao Eterna.

O relatório histórico [GRAFO_CONFLITOS_V4.md](GRAFO_CONFLITOS_V4.md) contém F1
0,7563 com ensemble. Ele não é uma célula comparável desta tabela: usava chamadas
adicionais de ensemble e outro fluxo físico. Reexecutamos o **código v4** sem
ensemble nos mesmos limites dos modos novos, em vez de comparar um resultado
histórico com condições diferentes. As chamadas de auditoria também são
separadas das de busca em todos os modos.

## Interpretação

O fallback amplia a construção em situações não representadas pelas preferências
gulosas e funciona sem registros. O cache reduz cálculos equivalentes sem
alterar a seleção legada. As famílias acrescentam diversidade efetiva, mas o
experimento evidencia o limite da fronteira e do ranking atual: diversidade
local e plausibilidade de motivos não garantem melhores interações físicas
globais. `fallback` permite usar o ganho de cobertura com menos mudanças na
seleção; `expanded`, padrão da evolução, mantém a exploração nova disponível e
mensurável. Não foram alterados os comparadores para favorecer um caso da
bateria, nem persistidas suas soluções.


## Correção posterior da comparação histórica

A investigação fatorial da arquitetura de pesquisa persistente separou RNAeval
e ensemble. Com o mesmo v4, fronteira 128 e 576 folds MFE, desativar RNAeval local
reproduziu F1 0,7563; ativar 128 avaliações locais reproduziu 0,5755. Ligar ou
retirar ensemble não mudou esses resultados no modo de exclusão. Assim, a
explicação anterior baseada apenas nas condições de ensemble era incompleta:
a disponibilidade de RNAeval já alterava a construção e o candidato inicial.
A tabela anterior continua sendo uma comparação válida da configuração medida,
mas não representa o baseline v4 mais forte. Veja os quatro experimentos e seus
custos em [PERSISTENT_RESEARCH.md](PERSISTENT_RESEARCH.md).

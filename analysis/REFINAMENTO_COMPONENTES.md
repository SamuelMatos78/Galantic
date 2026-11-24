# Refinamento das conexões e reutilização estrutural

## Arquitetura examinada e problemas encontrados

A GLB v1 é um catálogo de **regras parametrizadas de sequência**, não uma coleção de fragmentos geométricos. `data/galantic.glb` tem 5.024 bytes e 306 registros: STEM tem 18 regras; UNPAIRED_REGION, HAIRPIN, BULGE, INTERNAL_LOOP, MULTILOOP e EXTERNAL_REGION têm 48 cada. ROOT não recebe regras. Cada registro ocupa 16 bytes, com CRC32, IDs estáveis, preferências de bases/pares e limites de comprimento. O formato continua documentado em [BIBLIOTECA_GLB.md](BIBLIOTECA_GLB.md).

O parser aceita `.()` sem pseudonós e produz árvore: ROOT → região externa → hastes → loops → hastes filhas. Uma STEM agrega todos os pares consecutivos antiparalelos; suas duas fitas já são uma única unidade de propriedade, não duas peças independentes. “Haste dupla” pode significar essa hélice de duas fitas ou duas hélices separadas por loop: ambas as composições são atendidas sem criar um tipo novo. Círculos/arredondamentos não são tipos próprios: o fechamento terminal é HAIRPIN, o desvio assimétrico é BULGE e a conexão entre duas hastes é INTERNAL_LOOP. Um círculo desenhado não significa cadeia covalentemente circular, que não é suportada.

Cada nucleotídeo pertence a exatamente um nó. Loops referenciam pares pertencentes às hastes vizinhas. Todas essas classes já tinham conexões implícitas, mas as interfaces eram somente `Pair {left,right}`: faltavam vizinho, papel, continuidade e uma operação explícita de compatibilidade. UNPAIRED_REGION existe no catálogo, mas o parser atual atribui posições desemparelhadas às regiões/loops e nunca gera esse tipo isolado.

Na amostra controlada de dez alvos: **23 STEM, 16 HAIRPIN, 4 MULTILOOP, 2 INTERNAL_LOOP, 1 BULGE, 10 EXTERNAL_REGION e 10 ROOT**. São frequências de instâncias nesta amostra, não de todos os puzzles. As regras v1 não são redundantes no catálogo inteiro, mas podem ser equivalentes em um comprimento específico: todas as regras de um nó sem posições próprias; políticas de loop com uma posição e a mesma permutação; políticas de STEM cuja sequência de preferências coincida em todos os pares próprios. A instanciação repetia o CSP para esses aliases.

## Implementação

- `src/connections.c` acrescenta portas lógicas derivadas dos índices existentes. Cada porta descreve par orientado, componente e vizinho, papel (`stem_outer`, `stem_inner`, `loop_closing`, `loop_branch`), continuidade nas duas fitas, domínios das bases e máscara dos seis pares orientados. Os índices são zero-based no alvo original. Continuidade pode chegar a -1 ou `n` nas extremidades da cadeia; esses valores são sentinelas, não posições acessadas.
- `component_ports` expõe **até quatro portas por grupo lógico**; não são lados geométricos. Hastes têm duas portas, hairpins uma; loops internos/bulges duas; junções têm o grau necessário. Graus maiores que quatro são enumerados em grupos sem truncar conexões. Isso é uma vista paginada da junção original, não uma decomposição física em junções menores nem novas ligações artificiais.
- `ports_compatible` exige o mesmo par alvo, vizinhos recíprocos, papéis complementares, continuidade oposta nas duas faces da conexão e ao menos um par canônico permitido pelos dois domínios e máscaras. A unidade de conexão é um par com duas extremidades, não uma base isolada.
- O montador verifica todas as conexões antes das instanciações e avaliações energéticas. `template_instantiate` aplica a mesma verificação ao estado parcial: esse caminho é compartilhado com o reparo estrutural existente. Depois continuam as verificações CSP de sequência, cotas, mutações e pares. A porta faz um teste local necessário; não substitui o CSP global nem RNAfold. O reparo físico coordenado permanece intacto.
- `templates_equivalent` compara a ordem inteira de tentativas, não apenas o par preferido inicial ou a sequência resultante em um domínio particular. A montagem memoriza resultados de instanciação para aliases, por estado de entrada e nó. Também memoriza falhas. O cache é local, liberado a cada nó, com teto de **4 MiB de scratch**; se não couber, usa o caminho anterior.
- **Todas as inserções da fronteira são reapresentadas na ordem original**, inclusive as dos aliases, com o ID da regra original. Eliminar essas inserções alterava a seleção aproximada: um candidato removido pode reentrar em uma reapresentação posterior. A solução final evita o CSP repetido e preserva essa dinâmica. Energia é calculada depois da recuperação, no mesmo contexto e ordem anteriores.
- Os relatórios mantêm os campos antigos e acrescentam papel, vizinho, grupo/slot e continuidade nas interfaces, além de `interface_checks`, `interface_rejections` e `equivalent_instantiations_reused`. `variants` continua contando chamadas efetivamente instanciadas; consultas e IDs de templates mantêm a ordem original.

**Não houve alteração dos arquivos GLB**, do leitor/escritor, do catálogo, dos parâmetros termodinâmicos ou da política de reparo. Não há dependências novas. A hierarquia existente já deriva compostos de peças menores: não foi necessário persistir variantes para cada combinação de loop e hastes.

## Composições concretas

| Alvo dot-bracket | Composição |
|---|---|
| `((...))` | região externa → haste de dois pares → hairpin |
| `((..((...))..))` | haste externa → loop interno de duas portas → haste interna → hairpin |
| `((.((...))))` | duas hastes ligadas por bulge assimétrico |
| `((..((...))..((...))..))` | haste de entrada → multiloop com três portas → duas hastes com hairpins |
| `((..((..((...))..((...))..))..((...))..))` | junções ramificadas aninhadas |
| `((..(...)..(...)..(...)..(...)..(...)..))` | multiloop com seis portas, enumeradas em dois grupos |

Os loops emprestam os pares de fechamento das hastes; não duplicam a propriedade das bases nem suas regras de pareamento. Comprimento próprio e intervalo da subárvore permanecem distintos.

## Comparação controlada

Baseline: cópia completa do código C e Makefile **antes das alterações**, preservada em `analysis/baselines/structural-v1.tar.gz`. Mesmo compilador e flags `-O2 -std=c11 -Wall -Wextra -Wpedantic`, mesma máquina, arquivo GLB e orçamento em cada modo. O SHA-256 da GLB e dos executáveis está no resumo reproduzível. Nenhum caso novo usa 5701158; sua regressão preexistente continua em `make test`.

Montagem: dez casos, incluindo um impossível, três repetições alternando executáveis, limite de 8 candidatos, `--no-fold --max-evals 0`. Os tempos abaixo são **somas das medianas por caso**, não mediana conjunta nem teste de significância. RSS é o máximo entre as medianas por caso; cada solver é iniciado por um processo shell pequeno para evitar que o high-water inicial de um filho Linux reflita o RSS do Python do benchmark.

| Métrica de montagem | Antes | Depois |
|---|---:|---:|
| Casos com candidato estruturalmente admissível | 9/10 | 9/10 |
| Casos impossíveis rejeitados | 1/10 | 1/10 |
| Nós dos alvos, incluindo ROOT | 66 | 66 |
| Candidatos completos retidos na raiz (soma) | 72 | 72 |
| Instanciações efetivas | 9.594 | 5.226 |
| Reutilizações de instanciação equivalente | 0 | 4.368 |
| Combinações de filhos | 797 | 797 |
| Rejeições de tentativas pela montagem/CSP | 228 | 228 |
| Rejeições residuais internas ao propagador | 142 | 136 |
| Verificações explícitas de interfaces | 0 | 12.392 |
| Rejeições pela nova interface | 0 | 0 |
| Tempo de montagem | 303,90 ms | 261,10 ms |
| Tempo total | 322,67 ms | 280,75 ms |
| Pico RSS (critério acima) | 5.382.144 B | 5.410.816 B |

São **45,5% menos instanciações**, com **14,1% menos tempo de montagem** nesta execução. O número de combinações não diminui: a busca aproximada é preservada. A pequena queda de rejeições residuais mede chamadas CSP evitadas, não novos candidatos aceitos. A nova validação de portas não rejeitou nada adicional nos alvos válidos já decompostos corretamente; não há evidência de redução da taxa de incompatibilidade nesses casos.

| Caso | Instanciações antes → depois | Montagem antes → depois (ms) |
|---|---:|---:|
| synthetic_basic | 576 → 176 | 2,00 → 1,34 |
| components_hairpin | 450 → 74 | 3,88 → 2,15 |
| components_internal | 978 → 602 | 28,43 → 25,25 |
| components_bulge | 978 → 410 | 19,34 → 12,50 |
| components_multiloop | 1.044 → 668 | 47,64 → 43,56 |
| components_capacity_unsat | 0 → 0 | 0,00 → 0,00 |
| pair_quotas_nested | 1.104 → 680 | 100,65 → 85,77 |
| single-pair | 576 → 104 | 1,05 → 0,68 |
| nested-branches | 2.016 → 1.520 | 55,47 → 50,93 |
| five-branches | 1.872 → 992 | 45,44 → 38,91 |

Validação física: quatro fixtures (hairpin, internal, bulge, multiloop), **uma execução por caso**, limite de 32 candidatos, orçamento de 128 avaliações locais e 64 folds em ambas as versões. Resultado: **4/4 folds exatos**, quatro chamadas RNAfold, 104 candidatos iniciais retidos e a mesma sequência selecionada nas duas versões. Instanciações: 8.490 → 3.410; tempo agregado de montagem: 250,03 → 203,84 ms; tempo total: 290,78 → 246,50 ms. Pico RSS: 9.682.944 → 9.752.576 bytes, RSS do processo solver; não inclui a memória dos processos RNAfold filhos. **RNAeval local estava indisponível neste ambiente (zero chamadas em ambas as versões)**; portanto não se demonstrou economia de avaliações energéticas locais. RNAfold continua sendo executado para validar os candidatos físicos.

As sequências selecionadas e contagens de candidatos coincidiram em **todos os 14 casos/modos comparados**, com sequências estáveis nas repetições. O benchmark verifica essa igualdade. Isso não é prova de equivalência universal de toda fronteira para qualquer puzzle ou orçamento.

## Testes e reprodução

`make test` passou: testes core, pares, grafo de conflitos, **novo test-connections** e integração Python completa com RNAfold. Registro em make-test.log. A versão anterior também passou na suíte original antes da edição.

O novo teste verifica nove composições, hastes de um e dois ou mais pares, loops, junções aninhadas e de grau alto, enumeração completa dos grupos, domínios fixados, máscaras de pares e preservação de índices. Verifica seis classes negativas: continuidade, máscara de pareamento, domínio de base, vizinho, papel e índices. Uma interface adulterada no componente interrompe a montagem com `interface_rejections=1`, **zero instanciações e zero chamadas energéticas**. Todas as construções retidas dos casos de teste passam `constraints_complete`. Compara também os resultados de todas as regras contra representantes equivalentes sob três contextos de domínios/atribuição parcial. A integração anterior continua cobrindo locks, quotas, mutações, integridade, round-trip GLB v1, reparo e aceitação física.

Reprodução do baseline e comparação, sem reescrever relatórios anteriores:

```sh
mkdir -p /tmp/galantic-v1
# A pasta deve estar vazia para esta reprodução.
tar -xzf analysis/baselines/structural-v1.tar.gz -C /tmp/galantic-v1
make -C /tmp/galantic-v1 all
make test
python3 tests/benchmark_connections.py --baseline /tmp/galantic-v1/build/galantic-solve
```

Os relatórios novos ficam somente em `local-data/results/component-connections/`; o benchmark anterior e seus arquivos não foram alterados. Os alvos sintéticos adicionais são gerados pelo script em diretório temporário e permanecem reproduzíveis no código.

## Limitações

- As portas validam conexões da árvore do **alvo fornecido**; não há montagem livre de novos alvos, rearranjo de índices ou descoberta de topologias. Grupos de quatro são vistas de uma junção, não uma nova gramática hierárquica. A classificação continua determinada pelo parser existente.
- Domínios de bases e pares são aplicados em tempo de instanciação, sem serializar portas particulares de cada puzzle na GLB. Novas restrições persistentes de interface exigiriam versionamento próprio.
- Compatibilidade local não garante satisfação conjunta de cotas, ausência de contatos alternativos ou dobramento correto. CSP e RNAfold permanecem necessários. Pseudonós e cadeias covalentemente circulares continuam fora do escopo.
- A fronteira e as políticas de sequência continuam incompletas. A cobertura medida é a dos casos ensaiados; não se afirma expansão da classe de estruturas suportadas.
- O cache limitado troca memória por chamadas CSP. Caso o scratch exceda 4 MiB, a otimização daquele nó é desativada. Não se reivindica menor memória: houve pequeno aumento medido, e o teto é adicional às fronteiras existentes.
- Os resultados de tempo são locais, com amostra pequena; não sustentam generalização estatística. Não houve ganho adicional de rejeição topológica nos casos controlados, nem redução de chamadas RNAfold. O benefício demonstrado é reutilização de trabalho estrutural/CSP com os mesmos resultados amostrados.

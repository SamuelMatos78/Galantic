# Motor estrutural executável — 14/11/2026

> Atualização de 15/11/2026: cotas quantitativas AU/GU/GC, domínios orientados de pares, viabilidade residual e regressão 11098075 estão implementados. Consulte [RESTRICOES_DE_PARES.md](RESTRICOES_DE_PARES.md) para a semântica nativa e os novos testes; a descrição abaixo registra o núcleo inicial.

Este documento descreve o núcleo implementado segundo o contrato de construção por componentes e o adendo da fábrica independente. `ARQUITETURA_MINIMA.md` e `PLANO.md` registram a exploração e o protótipo anteriores; algumas afirmações históricas sobre ausência do fixture/ViennaRNA não descrevem mais o ambiente atual.

## Auditoria e preservação

Foram lidos os dois documentos, os executáveis C existentes, Makefile e fixtures. O corpus local `local-data/puzzles/puzzle-11098074.json` contém um alvo aberto de 15 bases, início todo A, locks livres, `U,4,G,4,C,4`, folder `Vienna`, tipo `Progression` e um script de tutorial. O bundle local `eterna-local/main.cec8f11d0604bd505198.js` confirma a semântica das restrições A/U/G/C: `currentCount >= minCount`. Nenhum bundle foi incorporado ao novo motor.

RNAfold 2.8.0 funciona no PATH. RNAeval 2.8.0 está no diretório local de build do ViennaRNA, selecionado por `RNAEVAL_BIN` nas execuções registradas. `src/eterna_solve.c` e `src/eterna_validate.c` foram preservados. Os novos alvos foram acrescentados ao Makefile; nenhuma submissão ou acesso de rede foi implementado.

## Contratos e módulos

| Módulo | Responsabilidade efetiva |
|---|---|
| `galantic.h`, `common.c` | Contratos, tipos, bitmasks, utilitários e limites |
| `structure.c` | Árvore hierárquica, ownership de posições, pares, interfaces e pós-ordem |
| `puzzle.c` | JSON bruto/envelope, objetivo simples, locks, domínios e restrições |
| `constraints.c` | Propagação canônica, capacidade exata por fluxo e limites conjuntos de composição/mutações |
| `library.c`, `library_main.c` | Formato GLB, acesso indexado, fábrica BUILD/UPDATE/INSPECT/VERIFY |
| `components.c` | Instanciação determinística de famílias parametrizadas sob restrições |
| `assembler.c` | Composição dos filhos em pós-ordem, resumo, deduplicação e fronteiras limitadas |
| `compatibility.c` | Contatos canônicos indesejados e possíveis hastes alternativas de dois pares |
| `thermodynamics.c` | Adaptador CLI seguro, custos locais, cache energético, RNAfold e decomposição do alvo |
| `repair.c` | Conflitos → ownership/interfaces → substituição de componente ou grupo pai/filhos |
| `solve_main.c` | Orçamento físico, candidatos anteriores, relatórios e códigos de saída |

A fábrica liga apenas `library_main.c`, `library.c` e `common.c`. Não liga nem chama o montador ou ViennaRNA. O montador exige `--library`; abre o arquivo somente para leitura e não gera componentes persistentes. Instanciar uma regra armazenada altera apenas o estado da resolução. A cópia isolada do montador é testada sem a fábrica ao lado.

## Árvore como espaço de decisão

`ROOT → EXTERNAL_REGION` representa a região externa inteira e suas hastes. Uma STEM reúne pares consecutivos máximos e possui como filho o loop que fecha. Um loop sem hastes filhas é HAIRPIN; com uma haste e folga em um lado é BULGE; com folga em ambos é INTERNAL_LOOP; com várias hastes é MULTILOOP. As posições desemparelhadas pertencem ao loop/exterior correspondente; não se introduz um nó por base. A biblioteca também disponibiliza UNPAIRED_REGION para extensão/composição futura.

Cada posição pertence exatamente a um nó; intervalos de subárvores podem sobrepor-se por aninhamento. Pares de interfaces referenciam bases pertencentes ao próprio nó ou a vizinhos: fechamento parental e pares externos das hastes filhas. Orientação é sempre índice esquerdo 5′, direito 3′. A pós-ordem coloca filhos antes dos pais. Relatórios incluem IDs, pais, posições, pares, interfaces, bases de fronteira, domínios, locks, restrições incidentes, template selecionado e estado de construção. Os índices são **zero-based**.

Aceita-se somente dot-bracket `.()` balanceado sem pseudonós. Comprimento implementado: 1–512 bases. Símbolos adicionais são rejeitados explicitamente. Hairpins curtos podem ser representados estruturalmente; a representação não afirma que o modelo físico os permita.

## Restrições antes da física

Cada domínio é uma máscara de quatro bits: A=1, U=2, G=4, C=8. Os seis pares são GC/CG/AU/UA/GU/UG. Locks intersectam domínios; a consistência de arco dos pares remove parceiros incompatíveis. Contagens certas e possíveis e limites de mutação propagam escolhas determinadas.

Suporte obrigatório implementado:

| Nome | Semântica |
|---|---|
| `A`, `U`, `G`, `C` | Contagem mínima, confirmada no bundle local do Eterna |
| `MUTATION` | Máximo de diferenças em relação a beginseq |
| `MINMUTATION` | Mínimo de diferenças em relação a beginseq |
| `MAXA`, `MAXU`, `MAXG`, `MAXC` | Extensão **local** documentada de contagem máxima; não afirma nomes equivalentes no Eterna |

Aceitam-se a string alternada nome/valor e arrays `{name,args:[inteiro],hard:true}`. Um campo local opcional `domains` contém um array de strings, como `['AU','G','AUGC']`, uma por posição. Nomes ou argumentos não suportados permanecem em linhas `UNSUPPORTED`; os outros estados são `SATISFIED`, `VIOLATED` e `INDETERMINATE`.

O teste exato de contagens agrupa posições pelos 15 domínios possíveis e resolve uma circulação com limites inferiores/superiores por base. Uma escolha de A e uma de U não podem gastar a mesma capacidade compartilhada. Testes com 20 mil instâncias pequenas confrontam esse fluxo com enumeração exata.

Quando composição e mutações estão simultaneamente restritas, um segundo fluxo agrupa também a base inicial e calcula os extremos exatos de mutações da atribuição de contagens. Testar suporte de cada valor permite remover, por exemplo, U de domínios quando todas as mutações disponíveis já são necessárias para G/C. Há três mil testes adicionais que confirmam a preservação de todas as atribuições viáveis pequenas.

**Limite da prova residual:** pares correlacionados e eventuais lacunas entre contagens de mutação atingíveis não são completamente representados no fluxo de atribuição. Seus resultados são limites conservadores; passar no fluxo não prova viabilidade conjunta dessas condições. As escolhas de pares propagam novamente e a sequência completa é recontada antes de cada RNAfold. Falha da propagação prova impossibilidade dentro das condições suportadas; esgotamento do construtor limitado não prova impossibilidade.

`rscript`, múltiplos objetivos, oligos, anti-alvos, caudas, boosters, barcode, parâmetros físicos solicitados não implementados e recursos similares são explicitados em `unsupported_features`. No caso real, a única pendência é `rscript`: o tutorial não é executado nem presumido irrelevante. Não existe caminho que aceite uma restrição desconhecida como satisfeita.

## Templates e montagem

A biblioteca v1 armazena 306 regras, não um catálogo de sequências concretas:

- 18 famílias de haste: seis pares preferidos × três políticas (uniforme, orientação alternada e ciclo de pares).
- 48 famílias para cada um dos seis tipos restantes: 24 ordens de bases × duas políticas (blocos e ciclos).

As regras aceitam comprimento parametrizado e domínios do puzzle. Na instanciação de uma haste, todos os pares da haste seguem a política coerente; alternativas só são consideradas quando a propagação invalida a preferência. Para regiões desemparelhadas, a política distribui bases sob a capacidade residual. Essas atribuições internas são a implementação de um componente inteiro, não uma busca inicial de mutações individuais. Não se materializa o espaço 4^N nem todas as sequências de um loop.

Cada nó recebe fronteiras dos filhos, combina suas interfaces, rejeita união inviável e instancia regras para suas posições. Resumos retêm sequência parcial, composição, mutações, risco, energia conhecida/contexto e proveniência dos templates. Domínios residuais são derivados de um único Puzzle compartilhado mais as atribuições, evitando copiar objetos de restrição em cada estado.

**Equivalência exata:** somente sequências parciais idênticas no mesmo nó são deduplicadas. Mesma composição e mesmo par de fechamento não bastam: posições internas podem participar de contatos futuros. O cache energético também exige sequência e topologia idênticas no mesmo contexto físico da execução.

A fronteira limitada procura preservar estratos de composição e candidatos não dominados por risco, mutações e energia quando comparável. Descartar outros candidatos é **aproximação**, registrada por `truncated`; não é apresentado como dominância física segura. O limite padrão é 32 e é configurável. Além desse limite, as próprias famílias são uma amostragem incompleta; mesmo sem truncamento não há prova de exaustividade.

## Física e interfaces

Não há uma constante inventada para “qualidade de GC”. Quando RNAeval está disponível, a montagem avalia subárvores fechadas com suas sequências e interfaces completas:

1. Em STEM, usa a energia RNAeval da subárvore menos seu termo de exterior, que depende do contexto de inserção.
2. Ao completar EXTERNAL_REGION, usa a energia da estrutura-alvo inteira, incluindo o exterior.
3. Em loops abertos sem fechamento parental atribuído, a energia fica **desconhecida**. O pai avalia o contexto quando suas bases estão disponíveis.

Termos de empilhamento, hairpin, interior, bulge, multiloop, bases adjacentes e dangles provêm do ViennaRNA. O cache vive apenas no processo, com no máximo `--max-evals` entradas, e não atravessa condições físicas. Não há energias ou folds persistidos na GLB v1.

O orçamento padrão é 128 avaliações locais; falta do binário ou esgotamento preserva energia desconhecida e não causa uma aceitação física fictícia. A sequência selecionada recebe uma avaliação adicional do alvo e uma decomposição verbose; a soma dos termos locais é conferida contra o total e mapeada para IDs estruturais.

A ordenação final prioriza sinais de competição estrutural e usa a energia conhecida como critério adicional. **Energia baixa do alvo nunca garante que ele seja o MFE.** RNAfold verifica a sequência inteira. Os sinais de risco contam contatos canônicos fora do alvo com separação mínima de hairpin e sequências antiparalelas de dois contatos; são heurísticas sem unidades termodinâmicas, com falsos positivos e falsos negativos possíveis.

Condições registradas: modelo instalado padrão, 37 °C, dangles=2 e sal padrão. Versão RNAfold é consultada. A interpretação dos termos verbose é validada pela soma e sua falha permanece explícita; ela não afeta a comparação direta com o fold. Nenhum resultado local demonstra paridade com o Vienna modificado do Eterna.

## Reparo e recuperação

Diferenças de parceiros previstos/alvo localizam posições, seus componentes e vizinhos por interfaces. Primeiro tenta-se substituir o componente afetado; depois reconfigurar o nó com filhos afetados. Toda proposta precisa passar nas restrições completas. Fronteiras anteriores e sequências já verificadas são preservadas; não há condição de melhora monotônica da distância para explorar um reparo. Candidatos repetidos não consomem outro RNAfold na execução.

O fixture `components_repair.json`, com `--candidate-limit 1 --max-evals 0`, demonstra um reparo físico real: `GCAAAAUGC` dobra aberta; a troca da haste produz `GCGAAACGC`, que dobra exatamente em `(((...)))`, com dois RNAfolds e profundidade de reparo 1. Desabilitar custos locais nesse teste força o conflito; com eles habilitados, uma haste adequada pode ser escolhida já na montagem.

O reparo também é limitado; não promete resolver todo conflito. Não se usa fallback de mutações individuais nessa versão, pois os casos de aceitação foram tratados por substituição de componentes.

## Instrumentação e validação

Os JSONs registram a árvore, domínios propagados, template efetivamente selecionado em cada nó, templates consultados, variantes instanciadas, uniões tentadas, rejeições, deduplicações, descartes aproximados, restrições e recursos desconhecidos. `domain_bits_removed` soma remoções efetivas em todos os estados de tentativa, não posições únicas; `determined`/`alternatives` contam decisões internas de instanciação. Não há contador hipotético de “combinações evitadas”.

`queries` conta consultas indexadas; `reused` conta registros de templates retornados, incluindo consultas repetidas; `components_effectively_assembled` conta os nós não ROOT de uma construção completa. Cache da biblioteca e cache de energia possuem contadores distintos. `assembly_ms` inclui avaliações de componentes; `assembly_nonphysical_ms` as desconta. `component_energy_ms`, validação final, reparos e acesso à biblioteca são separados; tempos de reparo incluem seu trabalho físico e podem sobrepor-se a esse contador. Não some contadores de tempo sobrepostos.

Cada tentativa física possui sequência, origem de reparo, estrutura, energia, pares corretos/ausentes/indesejados e correspondência exata. Chamadas de componentes RNAeval, RNAfold, avaliação final, decomposição e sondagens de versão são discriminadas. Processos usam pipes e `execvp`, sem shell, com prazo e encerramento do grupo do processo.

`make test` verifica árvores, domínios, fluxos, biblioteca em processos independentes, orçamentos, corrupção com/sem CRC válido, atualização, montagem sem fábrica, imutabilidade do arquivo, cache, desconhecidos, casos físicos, reparo e timeout. `make benchmark` gera os artefatos comparativos em `local-data/results/`. ASan/UBSan também foram executados sobre o núcleo e o multiloop; LeakSanitizer foi desabilitado porque o ambiente usa ptrace, incompatível com essa ferramenta. Não se afirma uma verificação de vazamentos por LeakSanitizer.

## Resultado comparativo registrado

Os valores completos e tempos medidos estão em local-data/results/summary.json; os relatórios individuais guardam evidência por chamada.

| Caso | Resultado |
|---|---|
| Protótipo real 11098074 | `AAAAAAAAAAAAAAA`; aberto exato; três contagens não suportadas |
| Novo montador real 11098074 | `UCAGUCAGUCAGUCG`; U=4/G=4/C=4; aberto exato; um RNAfold; `rscript` pendente |
| Hairpin / bulge / interno / multiloop | Contagens e mutações combinadas satisfeitas; alvo exato em um RNAfold cada |
| Reparo com fronteira 1 e sem custo local | Haste substituída; alvo exato em dois RNAfolds |
| Fábrica 16 / 128 / 512 MiB | 306 templates em 5.024 bytes em cada orçamento |
| Biblioteca de 144 bytes → UPDATE | 1 → 306 templates; lacuna de cobertura inicial registrada |

O novo motor faz trabalho adicional de restrições, composição, diversidade e avaliação energética; **não é demonstrada vantagem de tempo sobre o protótipo**. O protótipo era mais rápido no alvo aberto porque aceitava todo A sem tratar suas contagens. Os tempos são uma medição local por caso, não uma comparação estatística de desempenho.

Limitações principais: catálogo inicial finito e genérico, 512 bases, sem pseudonós, sem execução de scripts, fronteiras/instanciação incompletas, residual conjunto conservador e sem paridade com o Eterna. Componentes compostos persistentes, DAG de subcomponentes e descoberta termodinâmica offline de motivos específicos ainda não foram implementados; não são simulados por módulos vazios. O que é reutilizado nessa primeira fábrica são famílias estruturais parametrizadas e suas políticas verificáveis.

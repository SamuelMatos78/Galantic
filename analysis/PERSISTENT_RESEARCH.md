# Galantic — Persistent Research Engine

## Resultado entregue

Modo C `--research` com arquivo versionado próprio, checkpoints atômicos,
retomada determinística, arquivo de candidatos preservados, nichos estruturais,
recombinação de componentes seguida de CSP, mutações coordenadas e controlador
com exploração reservada. A GLB v1 permanece em 306 registros / 5.024 bytes.
O fluxo legado continua disponível sem `--research` e foi comparado com o
snapshot anterior, inclusive na ordem completa das avaliações físicas.

A arquitetura funciona e reutiliza candidatos de F1 inferior. Isso **não
resolveu o 5701158 nem superou o baseline forte**: a pesquisa obteve
0,7200, enquanto o v4 reproduzido sem RNAeval local obteve 0,7563, ambos
com 576 folds MFE de busca. O estado final preserva 579
candidatos, 424 estruturas previstas distintas,
56 contribuintes e 52
contribuintes de F1 inferior. A união de contribuições cobre
70 dos 70 pares-alvo e
14 hastes completas; essa união **não é uma única
sequência que satisfaz o alvo**. SHAPE e aceitação Eterna continuam pendentes.

## Investigação dos baselines históricos

A comparação anterior atribuía a diferença 0,7563 versus 0,5755 principalmente
a ensemble e a condições de busca diferentes. A investigação identificou outro
fator decisivo: o relatório histórico tinha `local_energy_available=0`, enquanto
a bateria anterior usava 128 chamadas locais de RNAeval. Os candidatos iniciais
já eram diferentes antes do refinamento físico.

Recompilamos o v4 preservado em `analysis/baselines/structural-v1.tar.gz` e
executamos uma comparação fatorial. Mesmo puzzle, GLB, fronteira 128, beam físico
4, 64 folds iniciais + 512 físicos e modo `exclusion`; variam apenas RNAeval
local e ensemble. O arquivo histórico mais longo tinha 1.088 folds MFE e 258
chamadas de ensemble, totalizando 1.346 avaliações de sequência por RNAfold;
não o tratamos como uma execução de 576 chamadas totais.

| Orçamento RNAeval local | Ensemble | F1 | TP / FP / FN | Folds MFE | Chamadas ensemble | RNAfold total |
|---:|---|---:|---:|---:|---:|---:|
| 0 | não | 0,7563 | 45 / 4 / 25 | 576 | 0 | 576 |
| 0 | sim | 0,7563 | 45 / 4 / 25 | 576 | 66 | 642 |
| 128 | não | 0,5755 | 40 / 29 / 30 | 576 | 0 | 576 |
| 128 | sim | 0,5755 | 40 / 29 / 30 | 576 | 66 | 642 |

Desativar RNAeval local reproduz **0,7563 sem ensemble e com apenas 576 folds
MFE**, com o mesmo candidato inicial histórico. Ativá-lo reproduz **0,5755**,
também independentemente do ensemble nesta configuração. Isso demonstra o
efeito da ordenação/construção dependente da energia local **neste puzzle e modo
de exclusão**; não prova que RNAeval prejudica outros puzzles nem que ensemble
é irrelevante no modo de influência. O relatório anterior
[EVOLUCAO_GLB.md](EVOLUCAO_GLB.md) recebeu uma correção explícita.

O baseline forte utilizado para comparar a pesquisa é 0,7563, sem chamadas de
ensemble. Não escolhemos o baseline mais fraco para anunciar ganho.

## Arquitetura e persistência

A implementação está separada em:

- [research_state.c](../src/research_state.c): identidade, validação, diagnóstico,
  deduplicação, leitura e escrita do estado;
- [research_ops.c](../src/research_ops.c): reparo CSP geral, transplante estrutural,
  mutação e geração de propostas;
- [research.c](../src/research.c): populações, controlador, orçamentos, sinais,
  retomada e relatório;
- [research.h](../src/research.h): contratos e estruturas temporárias.

O arquivo `GALANTIC_RESEARCH_1` usa JSON explícito, sem serializar structs C.
Contém checksum FNV-1a de 64 bits do payload, contexto completo de avaliação,
configuração geradora, candidatos, tarefas já tentadas, contadores por estratégia,
filas, populações e histórico. FNV identifica e detecta corrupção acidental;
**não oferece autenticação criptográfica**. Deduplicação compara hash **e a
sequência inteira**, dentro de um contexto comparado byte a byte. Os IDs
monotônicos mantêm relações de pais e doadores mesmo quando deixam de ser
campeões.

Cada candidato mantém sequência e hash, estrutura prevista, TP/FP/FN/F1, energia
MFE, pares corretos e incorretos, diagnóstico de cada haste-alvo, componentes
corretos, quotas observadas, locks/domínios verificados, mudanças desde o pai,
origem, doador, operação, geração, descobertas equivalentes e resultados das
avaliações. A primeira estratégia geradora é separada da estratégia responsável
pela avaliação. Uma proposta pendente redescoberta continua utilizável quando
seu gerador original está desativado. Resultados físicos importados por
`--research-import` **não são confiados automaticamente**: as sequências são
validadas e ficam pendentes no contexto atual. A retomada do mesmo estado é o
caminho que reutiliza os resultados físicos já verificados.

O contexto inclui alvo, sequência inicial, locks, domínios de bases e pares,
limites, requisitos, metadados relevantes, versão e fingerprint do executável
RNAfold, temperatura 37 °C, dangles 2 e uma tag de modelo configurável. Mudanças
incompatíveis são recusadas antes de substituir o arquivo. Alterações externas
a bibliotecas dinâmicas ou a parâmetros instalados não devem ser feitas
silenciosamente: use uma nova tag/contexto. A retomada reproduzível também exige
a mesma GLB, semente, fronteira, pacote e limite de nós; máscaras de estratégias
e seleção podem mudar explicitamente para experimentos. O comando completo de
retomada registra essas escolhas.

### Checkpoint e interrupção

Um lock separado impede dois escritores. O estado é escrito integralmente em
arquivo temporário no mesmo diretório, sincronizado, substituído por `rename`
e seguido de sincronização do diretório. Leitura verifica formato, checksum,
contexto, limites e candidatos, recomputando os diagnósticos físicos armazenados.
JSON truncado, conteúdo extra e contexto incompatível são recusados. O leitor
de snapshots limita o texto a menos de 2 GiB, além do limite configurado.

Antes de chamar RNAfold, o motor persiste uma reserva `IN_FLIGHT`, já cobrada no
orçamento. SIGINT, SIGTERM, SIGXCPU e SIGXFSZ solicitam parada em ponto seguro;
uma operação geradora ou um processo físico em andamento pode terminar antes
da parada. Após SIGKILL ou queda entre avaliação e gravação, o resultado pode
ser desconhecido: há no máximo uma repetição da sequência, novamente cobrada,
e a tentativa anterior fica `INTERRUPTED_RESULT_UNKNOWN`. Não se promete
execução física exatamente uma vez através dessa janela externa. Em execuções
normais, resultados conhecidos não são dobrados novamente. Após queda, o total
cobrado pode ser conservadoramente maior que chamadas cuja execução pôde ser
confirmada.

A posição do escalonador, contadores, tarefas e fila são persistidos. O teste de
16 folds contra 7 + retomada de 9 verifica a mesma ordem física, candidatos,
proveniência, diagnósticos e histórico. Reabrir um estado com solução local já
verificada consome zero folds novos.

### Limites de recursos

Há limites de candidatos, arquivo, memória estimada, nós CSP por proposta,
passos geradores, tempo cooperativo e folds por execução. A capacidade considera
reserva para serialização e histórico; existe guarda de RSS. A memória é um
limite operacional de alocações/admissão, **não um RLIMIT rígido de todo o
processo**. O RSS real é reportado. A serialização e operações já iniciadas podem
ultrapassar o prazo cooperativo. Ao atingir capacidade, o motor salva e para,
em vez de expulsar silenciosamente candidatos úteis. Aumentar capacidade/memória
permite continuar. Uma janela de 448 tentativas sem novas propostas também pode
encerrar o amostrador com `BOUNDED_STRATEGIES_EXHAUSTED`; isso não prova
impossibilidade do puzzle nem esgotamento de todo o espaço de sequências.

## Aproveitamento e geração

O arquivo preserva todos os candidatos admitidos enquanto houver capacidade.
As populações são visões distintas que podem compartilhar membros:

| População | Seleção/contribuição |
|---|---|
| Campeões globais | F1, hastes completas, componentes, TP/FP e energia, com desempate determinístico |
| Especialistas | Melhor cobertura em cada haste ou componente, independentemente do F1 global |
| Diversidade | Distância entre conjuntos de pares previstos e complementaridade dos pares/componentes corretos |
| Resolvedores | Contatos indesejados da origem ausentes no novo MFE; podem ter F1 inferior |
| Pendentes | Reservas por estratégia e avaliação com exploração das estratégias menos utilizadas |

A fronteira ativa reserva nichos; milhares de variantes de um gerador não mudam
a regra de exploração dos demais. As reservas não significam garantia de dobrar
todos os membros antes de um limite externo. O arquivo completo continua sendo
a fonte de especialistas e doadores, inclusive fora das visões ativas.

### Operações estruturais

Recombinação escolhe doadores com contribuição complementar observada e
transplanta posições próprias de um componente, incluindo **as duas fitas de
cada haste**. Reconsidera interfaces e competidores distantes observados no
receptor. Primeiro tenta reparar o entorno mantendo o transplante; se não
consegue, pode liberar também suas posições sob o mesmo orçamento total.
Uma pequena troca de capacidade em outra haste parcialmente incorreta permite
ajustes de quotas. Regiões corretas fora do grupo selecionado ficam fixas.

O CSP representa cada par-alvo como uma variável de seis orientações e cada
posição desemparelhada como uma variável de quatro bases. Usa menor domínio
primeiro e chama a propagação global existente a cada decisão. Domínios, locks,
restrições de composição/mutação e quotas AU/GU/GC são mantidos durante a
construção. Relações orientadas são verificadas explicitamente. Não é crossover
independente de nucleotídeos. Todo RNA completo passa novamente pelo RNAfold,
exceto equivalência exata de sequência e contexto já conhecida.

Mutações selecionam pares faltantes, janelas ou hastes inteiras, loops,
interfaces e endpoints de contatos concorrentes distantes. Variáveis de pares
mudam conjuntamente. Estagnação amplia grupos e altera a seleção de fontes.
O reparador de conflitos existente também participa como estratégia separada.
As propostas podem piorar o F1 global; isso não as torna automaticamente
inúteis ou matematicamente impossíveis.

## Validação em camadas

| Camada | Verificação/status |
|---|---|
| A | Alfabeto, comprimento, locks e domínios |
| B | Quotas, mutações, complementaridade e pares orientados permitidos |
| C | Interfaces e continuidade lógica da montagem |
| D | RNAfold completo, saída válida, energia finita e pares canônicos |
| E | Comparação exata de todos os parceiros com o alvo |
| F | Regras obrigatórias suportadas; desconhecidas ficam `UNSUPPORTED` |
| G | Eterna fica `PENDING_NOT_AUTHORIZED_OR_CONNECTED` |

A–C rejeitam o candidato antes do fold. Um risco heurístico alto ou F1 inferior
não é prova de impossibilidade. Uma construção parcial viável no CSP não prova
que uma poda limitada encontrará uma conclusão física exata. `supported_local_objectives_satisfied`
exige estrutura exata e todas as verificações locais suportadas. O relatório
mantém `all_objectives_verified=false` e aceitação externa desconhecida; não
houve submissão ao Eterna. Estados locais exatos com requisitos desconhecidos
são encerrados com pendências explícitas, sem vitória oficial.

## Controlador e experimento

Sete estratégias têm contadores de propostas, admissões únicas, folds,
progresso, trabalho e crédito observado. A política reserva exploração para
braços novos/pouco usados e, no restante, favorece recompensa por fold. Recompensa
inclui novas contribuições de pares/componentes e melhora do campeão. O bônus
por conflitos removidos exige uma contribuição estrutural globalmente nova
na mesma avaliação (`--research-credit contributions`, padrão). Na ablação
`--research-credit transitions`, toda remoção recebe crédito. Essa alternativa
expôs um ciclo de recompensa sem progresso: o CSP recebeu 447 de 576 folds no
controle, embora não melhorasse o campeão. O teste de regressão constrói
explicitamente trocas entre contatos incorretos sem contribuição nova e
verifica que elas não acumulam recompensa no modo padrão. Essa mudança usa o
arquivo de conhecimento e não uma regra específica do puzzle. O crédito não
depende apenas de F1. Tarefas têm chave de estratégia, fonte,
doador e operação; uma tarefa conhecida não é refeita indefinidamente. Sementes
são determinísticas. Aos 16 folds sem progresso, a política registra mudança de
estratégia/escopo e passa a considerar grupos maiores.

Crédito operacional não comprova superioridade científica. As comparações em
[benchmark_research.py](../tests/benchmark_research.py) partem do **mesmo estado
GLB avaliado** por semente, preservando o custo de 16
folds de bootstrap. Cada braço recebe mais 32 folds MFE. Há
três sementes (1, 2, 3), sete braços isolados e ablações
com todos os braços usando nichos, seleção por qualidade ou crédito de
transições. Propostas pendentes
comuns podem ser redescobertas e reutilizadas: o campo `evaluation_strategy`
permite distinguir isso de geração inédita. Os contadores de admissões e
redescobertas não são apresentados como número de folds economizados.

Os limites são iguais por comparação, e o resumo também registra o consumo
real. Se um braço esgota antes, o script compara adicionalmente o prefixo com
consumo comum. Cada resultado selecionado recebe uma auditoria física separada,
contabilizada fora do teto de busca. A execução longa usa exatamente 576 folds
MFE incluindo bootstrap, cruzando um checkpoint real. Tempos são de parede, sem
isolamento de CPU, e as três sementes não estabelecem generalização estatística
para outros puzzles. Os baselines reutilizados na repetição final foram
reexecutados no piloto e têm executáveis com hashes idênticos aos recompilados.

## Efeito separado das estratégias

F1 após o custo incremental comum, por semente; cada execução inclui o mesmo
bootstrap. Tempos incluem retomada, geração, checkpoints e folds.

| Estratégia | F1 sementes 1 / 2 / 3 | Mediana F1 | Folds novos reais | Mediana contribuintes | Mediana s |
|---|---:|---:|---:|---:|---:|
| glb | 0,6400 / 0,6400 / 0,6400 | 0,6400 | 32–32 | 8,0 | 6,36 |
| csp | 0,4839 / 0,4839 / 0,4839 | 0,4839 | 32–32 | 7,0 | 6,74 |
| parametric | 0,5645 / 0,5645 / 0,5645 | 0,5645 | 32–32 | 11,0 | 23,94 |
| mutation | 0,4839 / 0,4839 / 0,4839 | 0,4839 | 32–32 | 13,0 | 6,25 |
| recombination | 0,5738 / 0,5738 / 0,5426 | 0,5738 | 32–32 | 13,0 | 6,45 |
| conflict | 0,4839 / 0,4839 / 0,4839 | 0,4839 | 32–32 | 12,0 | 6,35 |
| diversity | 0,4839 / 0,4839 / 0,4839 | 0,4839 | 32–32 | 8,0 | 6,33 |
| all-niches | 0,5426 / 0,4839 / 0,4839 | 0,4839 | 32–32 | 7,0 | 23,85 |
| all-quality | 0,6202 / 0,6202 / 0,6202 | 0,6202 | 32–32 | 5,0 | 23,97 |
| all-transitions | 0,5426 / 0,4839 / 0,4839 | 0,4839 | 32–32 | 7,0 | 23,84 |

Esses resultados mostram efeitos no protocolo medido, não melhoria universal.
Recombinação pode aproveitar uma contribuição que o campeão não contém; isso
não garante superar GLB ou o reparador v4 completo. A comparação `all-niches`
versus `all-quality` separa o efeito da seleção de fontes do braço gerador
`diversity`. A qualidade das regiões transplantadas deve continuar sendo
reavaliada no novo contexto físico.

## 5701158 e progresso através do checkpoint

| Método | F1 | TP / FP / FN | Hastes completas do campeão | Componentes corretos do campeão | Folds MFE | Tempo total s | Pico RSS MiB |
|---|---:|---:|---:|---:|---:|---:|---:|
| v4 forte, RNAeval local 0 | 0,7563 | 45 / 4 / 25 | 9 | 18 | 576 | 34,98 | 24,88 |
| pesquisa persistente | 0,7200 | 45 / 10 / 25 | 9 | 17 | 576 | 173,35 | 70,04 |
| pesquisa, crédito por transições | 0,5645 | 35 / 19 / 35 | 7 | 14 | 576 | 176,41 | 78,76 |

O tempo da pesquisa soma bootstrap e as duas fases; o RSS é o máximo entre
elas, medido no solver sem somar os filhos RNAfold. A pesquisa mantém limites
GC satisfeitos, mas **não supera o v4 forte**.
O controle com crédito por transições é reexecutado pelo mesmo código e
orçamento, mudando apenas a política de crédito a partir do arquivo comum.
A união de contribuições após a retomada pode atingir todos os pares e hastes
sem que uma única sequência tenha essa estrutura; é o caso deste arquivo.
A melhoria sobre esse controle mede a correção de um viés operacional; não
é superioridade sobre o baseline forte. O F1 alto histórico também não era uma solução exata. A GLB e o puzzle são os
mesmos; não há regra geradora, sequência fixa ou teste por ID 5701158 no motor.

| Etapa | Folds acumulados | Melhor F1 | União de pares corretos | União de hastes completas | Contribuintes | Contribuintes com F1 inferior |
|---|---:|---:|---:|---:|---:|---:|
| bootstrap | 16 | 0,4839 | 40 | 8 | 3 | 2 |
| antes do checkpoint | 296 | 0,7200 | 65 | 13 | 37 | 36 |
| após retomada | 576 | 0,7200 | 70 | 14 | 56 | 52 |

O campeão pode estagnar enquanto a memória acrescenta regiões corretas e novos
doadores. Isso é **ganho de cobertura do arquivo**, não prova de ganho de F1 nem
de que as contribuições possam ser todas combinadas simultaneamente. O
CSV por avaliação separa o campeão da
união acumulada. O checkpoint intermediário foi removido da cópia enxuta; o
estado atual está em
`5701158.state.json`.

## Testes e reprodução

`make test` inclui as regressões anteriores e os testes
[test_research.c](../tests/test_research.c) e
[integration_research.py](../tests/integration_research.py): especialista de F1
inferior, complementaridade, ambas as fitas no transplante, CSP com regiões
preservadas, relações orientadas, locks, quotas, deduplicação exata, round-trip,
contexto/corrupção, retomada 16 versus 7+9, orçamento independente da ordem das
opções, propostas importadas, fila compartilhada entre estratégias, capacidade,
writer único, SIGTERM, SIGKILL, requisitos não suportados/externos pendentes
e ciclos de crédito sem novidade.

ASan/UBSan passaram tanto na unidade quanto no processo de pesquisa completo,
incluindo os contratos de persistência. LeakSanitizer foi desativado porque o
ambiente usa ptrace; não se alega teste de leaks por essa ferramenta. Logs em
validation. A auditoria Python reconta
independentemente quotas, locks, domínios orientados, TP/FP/FN/F1, hastes e
componentes de todos os candidatos avaliados dos experimentos. O fluxo legado
foi comparado ao snapshot `glb-evolution.tar.gz`, que preserva o código anterior
a esta arquitetura; a GLB não foi alterada.

```bash
make
RNAFOLD_BIN=/caminho/RNAfold RNAEVAL_BIN=/caminho/RNAeval make test
python3 tests/benchmark_research.py
```

O benchmark recompila os baselines; `--reuse-baselines` só aceita relatórios
medidos com executáveis de hash idêntico. Arquivos JSON brutos, manifestos de
fontes/executáveis e todas as opções estão em
summary.json. Os pilotos foram
preservados separadamente, sem substituir a comparação final.

## Retomada entregue

O orçamento científico desta execução terminou. Nenhum candidato útil admitido
foi removido do estado final. O comando emitido pelo próprio motor está também
em `research-phase2.json`, campo `resume_command`:

```bash
cd '/home/samuelm/Área de trabalho/bots/Galantic' && '/home/samuelm/Área de trabalho/bots/Galantic/build/galantic-solve' '/home/samuelm/Área de trabalho/bots/Galantic/local-data/puzzles/puzzle-5701158.json' '--research' '--library' '/home/samuelm/Área de trabalho/bots/Galantic/data/galantic.glb' '--research-state' '/home/samuelm/Área de trabalho/bots/Galantic/local-data/results/persistent-research/5701158.state.json' '--max-folds' '280' '--research-max-steps' '2000' '--research-seed' '1' '--research-memory' '268435456' '--research-max-state' '268435456' '--research-max-candidates' '2277' '--research-nodes' '50000' '--candidate-limit' '128' '--research-packet' '4' '--research-rnafold' '/home/samuelm/.local/bin/RNAfold' '--research-strategies' 'glb,csp,parametric,mutation,recombination,conflict,diversity' '--research-selection' 'niches' '--research-credit' 'contributions' '--research-context' 'installed-defaults'
```

Ele continua a partir dos contadores, populações, tarefas e fila existentes,
cobrando apenas o novo orçamento. Mais orçamento poderá ou não melhorar F1;
o valor da arquitetura é permitir testar outras escolhas com a memória
preservada e resultados auditáveis, sem repetir candidatos conhecidos como se
fossem novos. O objetivo científico exato e a aceitação oficial continuam em
aberto.

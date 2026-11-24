# Galantic v4 — Grafo dinâmico de conflitos

## Implementação

`src/conflict_graph.c` constrói, para cada dobramento observado, um grafo efêmero por posição. Arestas de pares-alvo são obrigatórias; pares não-alvo do MFE são hipóteses reversíveis; pares não-alvo do ensemble são influências com a probabilidade observada. O grafo conserva separadamente os domínios de base, parceiro-alvo, componente estrutural e componente conexo do grafo.

O reparador (`src/repair.c`) transforma os domínios dos pares-alvo e das posições desemparelhadas em variáveis de CSP. A propagação trata conflitos canônicos observados como incompatibilidades nas atribuições do modo de exclusão, mantendo os pares-alvo válidos. Se não encontra alternativas, remove a hipótese reversível de menor confiança e tenta novamente. No modo de influência, as mesmas arestas ordenam as atribuições e atribuem custo às sequências que preservam contatos concorrentes. Todas as propostas ainda passam por `constraints_complete` antes de qualquer novo RNAfold.

`--conflict-mode legacy|exclusion|influence` seleciona a ablação. O legado conserva a ordem v3. Os outros modos ordenam as propostas físicas pela soma de confiança dos contatos canônicos concorrentes ainda presentes; as arestas de ensemble usam probabilidades registradas pelo ViennaRNA. Esse custo é uma preferência para a busca, não uma energia termodinâmica nem uma prova de estrutura alternativa.

## Benchmark controlado

As três execuções v4 usaram o mesmo puzzle local, biblioteca, candidato inicial, 64 folds iniciais, 512 folds físicos, beam 4, ensemble ativo, RNAfold 2.8.0, 37 °C e dangles 2. As contagens seguintes são do solver; cada execução também teve uma avaliação final de ensemble. A tabela completa, sequências e instrumentação foram preservadas localmente em `local-data/results/root-reports/report-5701158-v4.json`.

| Modo | F1 | Certos | Faltantes | Indesejados | RNAfold | Tempo | Pico RSS |
|---|---:|---:|---:|---:|---:|---:|---:|
| v3 histórico | 0,7258 | 45 | 25 | 9 | 576 | 38,13 s | 25,61 MiB |
| v4 legado, orçamento igual | 0,7258 | 45 | 25 | 9 | 576 | 43,54 s | 26,95 MiB |
| v4 exclusão determinística | **0,7563** | 45 | 25 | **4** | 576 | 43,95 s | 28,10 MiB |
| v4 influência energética | 0,7317 | 45 | 25 | 8 | 576 | 43,73 s | 24,17 MiB |
| v4 exclusão, beam 8 e 1.024 folds físicos | 0,7563 | 45 | 25 | 4 | 1.088 | 81,27 s | 44,83 MiB |

A execução inicial da ablação foi descartada porque usava limite de candidatos 32. A tabela usa a repetição com `candidate-limit 128`, igual ao v3; os três modos começaram com o mesmo candidato.

A exclusão coordenada reduziu cinco contatos indesejados com F1 melhor que v3. O modo de influência melhorou modestamente sobre o legado, mas ficou abaixo da exclusão. Dobrar beam e orçamento físico não elevou o melhor F1. O reparo removeu contatos observados, mas não recuperou os 25 pares-alvo que continuam faltantes; portanto, a meta estrutural exata não foi alcançada.

As métricas de conflito são contagens de eventos: contatos observados contam pares não-alvo de cada MFE; eliminados contam contatos do MFE de origem ausentes no MFE da proposta reparada; recorrentes contam observações de pares de posições já vistos; hipóteses revertidas contam arestas removidas quando a exclusão não produziu propostas. Um mesmo par pode aparecer em mais de uma transição.

## Validação e limites

A sequência do melhor resultado é conferida novamente por uma chamada independente a `RNAfold --noPS --dangles=2 --temp=37`; a estrutura reproduzida e as contagens 45/25/4 coincidem com o relatório do solver. O limite GC ≤ 6 é satisfeito com 6 pares GC, e a verificação local de alfabeto, comprimento e locks passa. A estrutura prevista não é igual ao alvo.

SHAPE permanece não suportada. O campo `type` aparece como feature não suportada nos metadados; `rscript` é nulo no fixture. A validação local reporta `INDETERMINATE_UNSUPPORTED_FEATURES`; não houve submissão nem confirmação oficial no Eterna. Os parâmetros do RNAfold instalado não foram demonstrados equivalentes aos do puzzle oficial.

A biblioteca continua em 5.024 bytes, sem alteração. Não foram observadas lacunas de cobertura; o conflito é específico da sequência e da termodinâmica global, então triplicar os templates não tinha uma hipótese mensurável de ganho nesta rodada.

O próximo ganho provável é modelar alternativas estruturais como hastes/regiões concorrentes completas e avaliar sua energia/ensemble após movimentos coordenados maiores. O custo atual soma probabilidades marginais de pares e não representa interações não aditivas entre contatos nem uma vantagem de energia da estrutura-alvo sobre cada estrutura concorrente.

## Testes

`make test` passa com o teste novo `tests/test_conflict_graph.c`, que verifica arestas obrigatórias, contatos MFE reversíveis, influências de ensemble e um reparo CSP coordenado que preserva o par-alvo. Os testes existentes de estrutura, restrições quantitativas, persistência da biblioteca e tutoriais Eterna também passam.

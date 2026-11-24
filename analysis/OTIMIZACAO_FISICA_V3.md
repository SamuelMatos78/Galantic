# Galantic v3 — otimização física do puzzle 5701158

## Resultado

A v3 melhorou o candidato v2, mas não encontrou correspondência exata. O melhor resultado é uma construção admissível segundo as restrições suportadas, não uma solução local nem uma submissão aceita pelo Eterna.

| Métrica | v2 | v3 |
|---|---:|---:|
| Componentes montados | 29/29 | 29/29 |
| Candidatos viáveis iniciais | 128 | 128 |
| Pares corretos / faltantes / indesejados | 35 / 35 / 24 | 45 / 25 / 9 |
| F1 de pares | 0,543 | 0,726 |
| Dobras MFE por RNAfold | 64 | 576 (64 de montagem + 512 dirigidas) |
| Cálculos de ensemble | 0 | 66 (65 durante busca + 1 no melhor candidato) |
| Tempo total | 20,41 s | 38,13 s |
| Pico RSS | 18.362.368 bytes | 26.857.472 bytes |
| GC na estrutura-alvo | 6, limite 6 | 6, limite 6 |

A F1 aumentou 0,183. O resultado v3 tem 128 mudanças em relação à sequência inicial de 197 A. O estado final do relatório é `STRUCTURAL_CONFLICTS_REMAIN`; `complete_solution` permanece falso.

Sequência selecionada:

```text
AGAAUUAUAUCCCCCAUAUACGCGCAAAAAGCGCGCUUUUUCAUAUACCCCCUAUAUUAUAUCCCCCAUAUAAAAAACUAUAUCCCCCAUAUACUUUUUCAAAAACAUAUACCCCCUAUAUAUAUACCCCCUAUAUUUAAACCCCCUUUAAUUUUUCAUAUACCCCCUAUAUCCAAAAACUUUUUCAAAAACAUUCU
```

## O que mudou

O reparo físico agora usa o dobramento previsto para montar um CSP de conflitos. Cada variável é um par-alvo (com até seis orientações AU, UA, GU, UG, GC e CG) ou uma base-alvo desemparelhada. As arestas representam contatos não-alvo observados no MFE e pares não-alvo com probabilidade de ensemble ≥ 0,15. Propagação de domínios e busca limitada geram atribuições coordenadas; cada sequência completa passa por `constraints_complete` antes de voltar ao RNAfold. Assim, GC≤6, locks, domínios, pares-alvo e mutações são preservados durante a busca.

A busca física roda depois da montagem e da validação v2, para não substituir seus candidatos iniciais. O beam é determinístico, limita a dois candidatos por estrutura MFE, preserva sequência e restrições, e permite configurar `--physical-folds`, `--physical-beam` e `--ensemble`. A seleção ordena primeiro pela diferença de pares da estrutura-alvo; probabilidades do ensemble desempataram estados com a mesma qualidade MFE e também alimentaram os conflitos a reparar.

O ViennaRNA local não fornece `RNAinverse`, `RNAeval` nem bindings Python `RNA`; portanto não foi possível usar inverse folding ou calcular a energia da sequência sob a estrutura-alvo. O cálculo de ensemble foi implementado via `RNAfold --partfunc` e o `dot.ps`, sem depender desses programas.

## Conflitos restantes

O MFE v3 continua escolhendo 45 dos 70 pares-alvo e 9 pares extras. A probabilidade média dos pares-alvo é 0,408; 29 pares-alvo têm probabilidade ≥0,5. A probabilidade não-alvo máxima é 0,669 para os índices zero-based 75–95 (posições 76–96 em base 1). Esse contato une bases dos pares-alvo 76–182 e 96–178 e faz parte de um register concorrente em motivos AU repetidos.

O MFE tem energia −11,4 kcal/mol e o ensemble −16,93 kcal/mol, mas a diferença não pode ser interpretada como energia da estrutura-alvo: `RNAeval` não está instalado. O MFE v2 era −19,7 kcal/mol, apesar de ter menos pares-alvo corretos. Isso confirma que energia mais negativa, isoladamente, não ordena a correspondência estrutural. A frequência MFE no ensemble é 0,000126 e a diversidade é 41,56. Os termos mostram que a sequência continua distribuída por muitas estruturas alternativas; energia MFE isolada não confirma a estrutura desejada.

## Busca e limites medidos

- A busca de contato cruzado com beam 4 e 512 folds físicos alcançou 45/70, 9 extras e F1 0,726 em 38,13 s.
- Elevar o orçamento físico a 1.024 manteve o mesmo melhor candidato; total de 1.088 MFE folds e cerca de 56,6 s.
- Beam 16, com o mesmo limite de 1.024 folds, terminou em 45/70, 10 extras e F1 0,720 após 96,4 s, com pico RSS de 69.853.184 bytes. Mais diversidade não trouxe ganho nesse experimento; o relatório v3 conserva a configuração melhor e menor.
- Mutação de janelas de três pares também não superou o melhor de beam 4. O gerador foi removido da configuração final.
- O CSP de contatos utilizou 10.004 nós e produziu 1.952 atribuições completas no benchmark final; as tentativas e rejeições de propostas estão no relatório JSON.
- O propagador de compatibilidade binária trabalha com domínios de até 6 opções e revisa as arestas dos contatos. A busca de atribuições tem limite de 50.000 nós por origem; seu pior caso é exponencial no número de pares incidentes, mas o custo é limitado por esse orçamento e pelo beam. Memória adicional é O(N+E) para variáveis/arestas mais O(B·(L+K)) para um beam de B estados, sequência de comprimento L e até K=64 probabilidades de pares retidas por ensemble.
- `data/galantic.glb` permanece em 5.024 bytes. Não houve evidência de que ampliar a biblioteca até 50 MiB melhore a cobertura deste conflito físico.

Os limites de buscas e as métricas do ensemble são heurísticos de seleção. Cada candidato continua sujeito ao RNAfold completo. A enumeração de probabilidades usa os pares presentes no `dot.ps`; probabilidades abaixo do limiar de plotagem do ViennaRNA são tratadas como zero.

## Restrições e validação

GC≤6 foi satisfeito com 6 pares GC. A restrição SHAPE permanece `UNSUPPORTED`; `type` continua como metadado não suportado. A equivalência com o modelo do Eterna e a aceitação oficial não foram estabelecidas. `RNAfold` local foi identificado como ViennaRNA 2.8.0.

`make -B all build/test-core build/test-pairs` compilou sem warnings. `RNAFOLD_BIN=/home/samuelm/.local/bin/RNAfold make test` passou: testes de estrutura, fluxo de pares, biblioteca, constraints, puzzles 11098074 e 11098075, fixtures físicos e reparo.

O relatório reproduzível está em `report-5701158-v3.json`; o registro v2 permanece em `report-5701158-v2.json`.

## Próximo passo de maior impacto

Os últimos candidatos ainda alternam blocos inteiros de pares em registers concorrentes. A melhoria mais promissora é otimizar subestruturas inteiras com um modelo termodinâmico local capaz de valorar o contexto de empilhamento e comparar a estrutura-alvo com competidoras. Isso requer disponibilizar RNAlib/RNAeval ou integrar a interface de energia correspondente; aumentar a biblioteca de regras de sequência, por si só, não trata o conflito observado.

# Galantic

[English](README.md) · **Português (Brasil)**

Galantic é um projeto em C que roda localmente para explorar puzzles de estrutura de RNA do [Eterna](https://eternagame.org/). A pergunta de engenharia é: até onde um programa consegue avançar num problema combinatório grande, com recursos limitados e sem depender de um servidor para resolver?

O projeto nasceu de uma ideia do [Derisor](https://github.com/SamuelMatos78/Derisor), motor de decisão para Balatro: trabalhar com partes menores de um problema grande e medir onde o programa gasta tempo. No Galantic, o motor em C registra os resultados da busca separadamente da estrutura prevista pelo ViennaRNA. Execuções longas podem guardar o progresso localmente. Se o orçamento da execução acabar, o resultado fica incompleto; isso não prova que o puzzle não tem solução.

## Como interpretar um resultado

- **Correspondência parcial:** o F1 mede a concordância entre o conjunto de pares de bases previsto e o conjunto alvo. Uma nota alta não quer dizer que todos os pares coincidem.
- **Correspondência local:** a estrutura prevista coincide com o alvo e satisfaz as regras do puzzle implementadas no modelo local. Regras não suportadas continuam pendentes.
- **Aceitação oficial:** é independente do resultado local. Uma correspondência local não equivale à aceitação pelo Eterna, e uma previsão computacional não é validação experimental.

## Resultados históricos

| Medição | Resultado registrado |
| --- | --- |
| Tempo de montagem no puzzle 5823971 do Eterna | **7,640 s → 3,839 s** (cerca de 50% a menos nessa etapa); os candidatos e os históricos de dobramento comparados não mudaram. |
| Correspondência parcial no puzzle 5701158 do Eterna | **F1 de 0,92308**; 60 pares coincidiram e 10 ficaram faltando. O puzzle não foi resolvido. |

São observações históricas do relatório de 24 de novembro de 2026, não medições novas nem uma afirmação de ganho geral. Tempo de montagem não é o tempo total da execução.

## Organização e reprodução

- `src/`: motor em C e geração de relatórios.
- `fixtures/`: exemplos sintéticos pequenos incluídos no repositório.
- `tests/`: testes unitários e de integração. Parte da integração é ignorada se faltarem os dados locais dos puzzles.
- `Makefile`: define a compilação C11 com `make`, `pkg-config` e `json-c`. Os testes de integração e benchmarks também usam Python 3; as verificações computacionais de estrutura dependem do ViennaRNA.

Os arquivos dos puzzles e os resultados das execuções históricas não acompanham o repositório. As fixtures públicas documentam o comportamento esperado, mas não reproduzem sozinhas os benchmarks do corpus histórico.

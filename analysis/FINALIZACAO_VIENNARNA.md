# Finalização de hastes com ViennaRNA

No desafio 5701158, o melhor candidato do checkpoint tem 60 de 70 pares-alvo,
zero pares incorretos e 12 de 14 hastes completas. O RNAfold prevê energia de
−7,8 kcal/mol. O RNAeval atribui −1,6 kcal/mol ao alvo completo, uma diferença
de +6,2 kcal/mol. Os 70 pares-alvo já têm bases canônicas na sequência.
O desafio exige a estrutura exata e aceita até seis pares GC.

O motor A monta os componentes pela GLB e pelo CSP. O B enumera o domínio
local admissível. O C propõe reparos a partir de candidatos já dobrados,
repara as cotas pelo CSP e volta a dobrar a sequência inteira. Com zero pares
incorretos no campeão, uma busca guiada apenas pelos contatos incorretos da MFE
perde a oportunidade de examinar as estruturas que competem com as hastes
ausentes. [Arquitetura dos três motores](THREE_ENGINES.md) · Validação do campeão

## O que aparece ao forçar as hastes ausentes

Com a sequência do campeão, usando RNAfold 2.8.0, 37 °C e `dangles=2`:

| Condição do RNAfold | Pares corretos / incorretos / ausentes | Aumento de energia sobre a MFE livre |
| --- | ---: | ---: |
| Livre | 60 / 0 / 10 | 0,0 kcal/mol |
| Forçar haste 7 (73–185 a 77–181) | 65 / 0 / 5 | +3,3 kcal/mol |
| Forçar haste 10 (101–156 a 105–152) | 55 / 2 / 15 | +1,3 kcal/mol |
| Forçar as duas | 60 / 2 / 10 | +4,6 kcal/mol |

A haste 7 é compatível com os 60 pares do campeão no melhor dobramento
condicionado. A haste 10 desloca dez desses pares no seu melhor dobramento
condicionado. As restrições estruturais servem à sondagem. A validação de cada
proposta usa a MFE livre. [RNAfold e restrições estruturais](https://viennarna.readthedocs.io/latest/usage/tutorial/RNAfold.html) · [RNAeval](https://viennarna.readthedocs.io/en/latest/man/RNAeval.html)

## Teste controlado

O teste gera 480 propostas a partir do campeão. Cada proposta transfere um GC
de uma haste correta para uma haste ausente, mantendo os seis GC e todos os
pares-alvo canônicos. Cada braço dobra 32 propostas por haste, com 64
dobramentos livres no total. A triagem usa o RNAeval para comparar um alvo
intermediário, que reúne os 60 pares corretos e a haste em teste, com um pequeno
conjunto de estruturas concorrentes observadas. A amostragem uniforme usa o
mesmo conjunto de propostas. A triagem consumiu 1.440 avaliações de energia de
estruturas fixas, além do RNAeval do alvo completo após cada dobramento.

| Seleção | Melhor F1 entre as propostas novas | Pares corretos / incorretos / ausentes | Com haste ausente recuperada | Com pares recuperados e os 60 anteriores preservados |
| --- | ---: | ---: | ---: | ---: |
| Triagem ViennaRNA | 0,73171 | 45 / 8 / 25 | 14/64 | 0/64 |
| Amostragem, seed 1 | 0,83969 | 55 / 6 / 15 | 5/64 | 0/64 |
| Amostragem, seed 2 | 0,83969 | 55 / 6 / 15 | 3/64 | 0/64 |
| Amostragem, seed 3 | 0,80645 | 50 / 4 / 20 | 8/64 | 0/64 |

A triagem aumentou a frequência de recuperação de uma haste ausente, com perdas
nos pares antes corretos em todas as recuperações. Nenhum braço gerou uma
estrutura exata. Uma retomada do Galantic em uma cópia do checkpoint, com 64
dobramentos novos, também ficou em F1 0,92308 e status `INCOMPLETE`.

Em uma busca exploratória de 2.618 dobramentos com transferências sucessivas
de GC, um candidato recuperou a haste 7 e perdeu a 9, mantendo 60/0/10 e
reduzindo a diferença alvo–MFE de 6,2 para 5,9 kcal/mol. A repetição independente
com os executáveis RNAfold e RNAeval confirmou −6,8 kcal/mol na MFE e −0,9
kcal/mol no alvo. As mudanças de pares nessa sequência foram
`73–185 GU→GC`, `77–181 AU→GC`, `96–178 GC→UA` e `97–177 CG→UA`.

O `RNAinverse` também serviu de referência para o desenho inverso. Em uma
sondagem de três partidas livres a partir do campeão, as três saídas dobraram
no alvo exato com 12 a 16 pares GC. Em três partidas com os seis pares GC
e as citosinas preservados, alfabeto mutável AUG e mutações nas imediações das
hastes ausentes, o melhor resultado teve 55 pares corretos e dois incorretos.
O orçamento interno do RNAinverse é diferente do número de dobramentos
livres contabilizados no teste controlado. [RNAinverse](https://viennarna.readthedocs.io/latest/usage/tutorial/RNAinverse.html)

Os resultados sustentam usar o dobramento condicionado para diagnosticar
interferências. A triagem fica no benchmark. A contagem de pares
recuperados e perdidos no dobramento livre mostra se o reparo trouxe ganho
estrutural dentro do limite de GC.

## Reprodução

```bash
RNAFOLD_BIN=/caminho/RNAfold RNAEVAL_BIN=/caminho/RNAeval make -B -j4 test

RNAFOLD_BIN=/caminho/RNAfold RNAEVAL_BIN=/caminho/RNAeval \
  python3 tests/benchmark_vienna_finishing.py --seed 1 --output /tmp/finalizacao-1.json
```

A suíte completa passou, com os testes unitários, o preflight, as três
integrações e os 350 oráculos independentes da busca sistemática. A repetição
do benchmark com seed 1 reproduziu as estruturas, os escores e os diagnósticos
condicionados. [Código do benchmark](../tests/benchmark_vienna_finishing.py)

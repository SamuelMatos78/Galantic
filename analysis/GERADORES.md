# Motores de inverse folding como geradores

Estado da investigação para puzzles simples. Um gerador propõe sequências; não substitui o folder do Eterna nem o validador do servidor.

| Motor | Uso documentado | Adequação ao primeiro caso | Limite de equivalência |
|---|---|---|---|
| **ViennaRNA RNAinverse** | Busca sequências que atinjam uma estrutura secundária-alvo; aceita sequência inicial opcional e letras minúsculas para posições fixas. A API C expõe `inverse_fold` e `inverse_pf_fold`. | **Melhor candidato inicial** para alvos secundários simples e sequência fixa. Tem interface C e restrições básicas; pode gerar candidatos para o avaliador local. | Usa o modelo/versão de ViennaRNA, que pode diferir do folder Eterna. Não é prova de folding, score ou sucesso equivalente. A dependência ainda não está instalada nesta máquina (`RNAinverse` e headers ViennaRNA não encontrados). |
| **NUPACK Design** | Projeto de sequências para ensembles e complexos/multitubo, com restrições de projeto e especificação termodinâmica. | Pode ser relevante se um desafio exigir vários complexos/strands; desnecessário para o primeiro alvo simples. | Ferramenta/modelo de projeto distintos do Eterna e maior superfície de dependências; não é substituto direto da avaliação do Eterna. |
| **antaRNA** | Busca inverse folding baseada em colônia de formigas; há implementação pública com interface Python. | Pode servir como gerador alternativo para estruturas simples. | Não é biblioteca C mínima e traz runtime/dependências adicionais. Não oferece paridade com o folder Eterna por si só. |

## Recomendação

Não integrar gerador antes de capturar e avaliar um puzzle real pequeno. Depois da equivalência do avaliador, começar pelo ViennaRNA RNAinverse como proposta de candidatos, passando toda sequência pelo avaliador compatível com o Eterna. Manter engine e parâmetros explícitos; registrar versão, modelo termodinâmico e restrições. O gerador não decide aceitação.

## Fontes primárias

- ViennaRNA, tutorial de RNAinverse: <https://www.tbi.univie.ac.at/RNA/usage/tutorial/RNAinverse.html>
- ViennaRNA, manual de `RNAinverse`: <https://viennarna.readthedocs.io/latest/usage/man/RNAinverse.html>
- ViennaRNA, API C de inverse folding: <https://viennarna.readthedocs.io/master/api/inverse.html>
- NUPACK, documentação de Design: <https://docs.nupack.org/design/>
- antaRNA, repositório do projeto: <https://github.com/RobertKleinkauf/antarna>

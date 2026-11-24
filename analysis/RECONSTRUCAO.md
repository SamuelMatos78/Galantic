# Reconstrução independente do puzzle

## Modelo mínimo

**CONFIRMADO** quanto aos campos e transformações de entrada descritos no código; o recorte “mínimo” é **INFERIDO** para um solver do subconjunto simples. O objeto útil à avaliação é menor que o objeto inteiro do site. O código em `files[17]` (`PuzzleManager.parsePuzzle`, `Puzzle.getBeginningSequence`, `Puzzle.getSecstruct(s)`, `Puzzle.objective`) sustenta o seguinte modelo lógico:

```text
Puzzle {
  type: enum,                 // Basic, SwitchBasic, Challenge, Experimental, Progression
  initial_sequence: string,   // beginseq; se ausente, o cliente começa com A por posição
  locked: bitset,             // locks: x=travada; default desbloqueada; inclui regras de caudas
  targets: [Target],          // um por estado em objective; secstruct é obrigatório
  constraints: [Constraint],  // restrições nome/parâmetro, incluindo scripts referenciados
  soft_constraints: bool,     // SOFT marca fluxo de confirmação, não remove regras
  folder: string,             // motor de folding/score selecionado
  options: {...}              // só opções efetivamente usadas: caudas, barcode, oligos etc.
}
Target {
  secstruct: string,
  type: string,               // pseudoknot, aptamer, oligo, multistrand etc. quando aplicável
  sequence?: string,
  anti_secstruct?: string,
  structure_constraints?: bitset,
  anti_structure_constraints?: bitset,
  clamps?: ...,
  oligo(s)?: ...,
  demais parâmetros consumidos pelas constraints/folder
}
```

`id`, título, autor, descrição, recompensas, UI, votos e imagens não são necessários para a avaliação local. O ID é necessário para carregar o puzzle/submeter; title/comment/anotações são necessários para reproduzir a submissão humana, mas não a matemática de uma sequência.

A sequência inicial pode ser sintetizada quando ausente: a função do cliente cria `A` para cada posição-alvo. Não assuma isso para casos com oligos, caudas, estado multistrand ou início customizado; aplique a mesma lógica do parser e retenha a sequência fornecida quando existir. As posições travadas são dados necessários mesmo quando a sequência inicial é conhecida.

## Estado de busca e transições

**CONFIRMADO** para edição de puzzles de sequência fixa. Para puzzle comum com sequência de tamanho fixo, o estado mínimo para o solucionador é o vetor `nt[0..L-1]`, em `{A,U,G,C}`. Uma transição troca `nt[i]` por outra base permitida, respeitando `locked[i]`. O estado completo do editor tem undo blocks, estrutura desenhada, modo de exibição e anotações, mas esses itens não fazem parte da busca básica.

A estrutura-alvo pode ser reduzida de dot-bracket a vetor de parceiros `pair[i]` (`-1` se desemparelhado, índice parceiro se pareado), mais tipo de estado/máscaras. Para pseudonós, o parser permite codificação estendida e `pseudoknot=true`; um único parêntese simples perde informação. Preservar `objective` completo nos casos não simples.

As transições do jogador não têm preço universal. Uma função de custo opcional para otimização pode contar nucleotídeos diferentes do início; a regra oficial só existe se `MUTATION`, `MINMUTATION` ou outra constraint a determinar. Constraints experimentais podem considerar também a seleção de biblioteca.

## Avaliação local

**INFERIDO** como contrato independente; a implementação exata deve reproduzir o folder e constraints necessários. Modelo conceitual:

```text
evaluate(puzzle, candidate) -> {
  syntax_ok,
  length_ok,
  lock_ok,
  per_target: [{fold, metrics, constraints}],
  hard_constraints_ok,
  soft_constraints_ok,
  local_submit_eligible,
  unsupported_features[]
}
```

**CONFIRMADO** no cliente quanto às operações locais disponíveis; esta ordem é uma proposta de reprodução. Etapas reproduzíveis:

1. Validar alfabeto, comprimentos, máscara de travas e formato da estrutura.
2. Construir cada estado-alvo e as sequências/oligos completos conforme `type`, caudas, barcode e transformações do cliente.
3. Rodar o folder definido para obter pares, energia e probabilidades/métricas que ele suporte.
4. Avaliar as constraints implementadas localmente. `CONSECUTIVE_X,L` exige corrida máxima menor que L. Tratar constraints `SCRIPT`/feature desconhecida como não suportadas; não as tratar como satisfeitas.
5. Retornar “elegível localmente” apenas se as mesmas condições hard forem satisfeitas. Se houver restrição soft não satisfeita, indicar que o cliente apresenta confirmação antes de enviar.

A checagem de `SHAPE` é verificável no código: compara os pares naturais computados com os pares-alvo e respeita `targetAlignedStructureConstraints`. `checkValidCustomPairs` é uma validação adicional de consistência entre estrutura customizada, sequência/oligos e alvos; não substitui a avaliação por folding nem o servidor.

O core C aceita dot-bracket `.()` até 2.048 nt; estruturas maiores continuam preflight-only. O limite é de representação/solver, não uma alegação de viabilidade física: `LinearFoldE` e `SCRIPT` externos seguem como bloqueios explícitos nos puzzles de 1.317/5.193 nt. O GLB de 512 nt permanece legível com seus limites originais; uma expansão de biblioteca deve ser criada em caminho separado.

## O que exige motor externo ou servidor

- **Motor de folding compatível:** folding, energia livre, dotplot, acurácia esperada, melting point e resultados de probabilidade dependem do folder e da respectiva versão/dados. O bundle chama modelos/implementações nativos e assíncronos; os arquivos disponíveis são JS, não incluem um contrato C estável. Alguns folders têm requerimentos de runtime/modelo que não estão nesta pasta.
- **Constraints de script:** `SCRIPT.evaluate` roda scripts carregados pelo serviço de scripts. Sem o script e seu ambiente, a avaliação correspondente não é reproduzível.
- **Aceitação, ranking, ID, conquistas e estado do perfil:** dependem do retorno autenticado do servidor. Uma avaliação local não pode provar a criação da solução nem a associação ao usuário.
- **Síntese/resultado experimental:** depende de processo externo e dados de laboratório; sequência válida ou aceita não prova contribuição sintetizada.

## Resultado da reconstrução

**CONFIRMADO:** com o payload completo de puzzle, o modelo de estados e a lista de constraints, um solucionador em C pode reconstruir o problema algorítmico para puzzles que usem folding/constraints implementáveis localmente. Para um alvo secundário simples, sem script, oligos ou feature especializada, a representação fica essencialmente em sequência inicial, máscara de travas, parcerias-alvo, motor e parâmetros das constraints.

**INFERIDO:** não é possível afirmar igualdade byte-a-byte com a pontuação do Eterna sem a mesma versão de cada folder e sem validação do servidor.

**DESCONHECIDO neste diretório:** o payload real do puzzle 11098074 não foi capturado; o HAR contém só downloads de JS. Logo esta pasta, sozinha, não permite reproduzir um cenário concreto nem testar paridade.

## Fase 2 — parser e fronteira de equivalência

**CONFIRMADO no cliente:** `PuzzleManager.getPuzzleByID` lê o envelope `response.data.puzzle`; `PuzzleManager.parsePuzzle` lê `type`, `secstruct`, `objective`, `beginseq`, `locks`, `constraints`, `usetails`, `folder` e opções. `objective` é uma string JSON com estados que incluem `secstruct`. `Puzzle.getBeginningSequence` usa `beginseq` ou cria `A` por posição quando não há sequência, antes das regras de cauda.

O executável `build/eterna-validate` aceita um objeto `data.puzzle` isolado ou a resposta `{data:{puzzle:...}}` e a sequência candidata como argumento. Para as checagens determinísticas implementadas, o mínimo efetivo é:

- `type` (`Basic` ou `Challenge`) para limitar explicitamente o parser;
- `secstruct` e/ou `objective[].secstruct` para comprimentos e sintaxe dos alvos;
- `beginseq`, ou o default todo `A` confirmado pelo cliente;
- `locks` para posições imutáveis;
- `constraints` quando houver `MUTATION`/`MINMUTATION`.

`id` é metadado para associar relatório/referência, não altera a matemática local. `folder` é necessário para uma futura reprodução de folding, mas não entra na avaliação determinística atual. `usetails`, barcode e campos especiais são detectados como limite de cobertura; não são silenciosamente tratados como suporte.

**CONFIRMADO no código local desta fase:** valida alfabeto, comprimento, formato dot-bracket `().`, travas e limites de mutação. **NÃO IMPLEMENTADO:** folding, score, `SHAPE`, scripts, features especiais e submissão. Por isso um candidato que passa essas checagens retorna `INDETERMINATE_FOLDING_UNCHECKED`, nunca “solução aceita”. O comparador `--reference` emite `PASS_HARNESS_ONLY` para a expectativa sintética e só poderá emitir `PASS_SUPPORTED_FIELDS_ONLY` com referência manual rotulada `MANUAL_ETERNA_DISPLAY`; ainda assim só compara mutações. Consulte [PARIDADE.md](PARIDADE.md).

O fixture `fixtures/synthetic_basic.json` não veio do Eterna. O HAR não fornece resposta real, então ainda não há caso para declarar equivalente.

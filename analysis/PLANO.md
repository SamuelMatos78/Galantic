# Plano mínimo para um solucionador em C

> Plano histórico do protótipo. A implementação posterior segue o contrato de construção por componentes e a separação fábrica/montador, documentados em [MOTOR_ESTRUTURAL.md](MOTOR_ESTRUTURAL.md). A busca de mutações proposta abaixo não é o método do novo núcleo.

As decisões nesta página são **PROPOSTA**; os fatos de viabilidade referenciados vêm dos cinco documentos de análise.

## Escopo recomendado

Começar com puzzles `Basic`/`Challenge` de sequência fixa, alvo(s) secundário(s) simples, sem scripts, oligos, pseudonós especiais, boosters dinâmicos ou dados experimentais. Cada recurso fora do subconjunto deve resultar em “unsupported”, nunca em aceitação presumida. Expandir só quando os casos reais justificarem.

## Módulos mínimos

1. **Leitor de entrada** — aceitar o objeto bruto `data.puzzle` (ou envelope `{data:{puzzle:...}}`), verificar campos e converter `A/U/G/C` em 2 bits por base. O executável desta fase lê puzzle JSON mais sequência candidata pela linha de comando.
2. **Estado e travas** — armazenar sequência inicial, candidata e posições travadas; transição altera uma posição destravada. Guardar custo de mutações apenas se uma constraint exigir.
3. **Folder adapter** — uma função interna `fold(sequence, target/options) -> metrics` ligada à implementação/versão compatível com `folder`. Definir explicitamente engine faltante/incompatível.
4. **Constraints** — interpretar nome/parâmetros e retornar `{satisfied, value, supported}`. Implementar primeiro validações determinísticas (travas, sequência, mutação, composição, pares) e adicionar constraints de folding após o adapter.
5. **Busca** — gerador de mutações que preserva travas, ranking dos candidatos pelos critérios do puzzle, cache de folds por sequência e parada por limite local de tempo/memória. O algoritmo de busca não altera as regras de validação.
6. **Relatório/submissão separado** — serializar candidato e resultado local; manter qualquer cliente de rede fora do solver até existir autorização/documentação de API standalone. **Confirmado nesta fase:** `build/eterna-validate` faz parsing e checagens determinísticas mínimas; não faz folding nem submissão.

## Entrada mínima proposta

```json
{
  "puzzle_id": 11098074,
  "type": "Challenge",
  "initial_sequence": "...",
  "locked": "...",
  "targets": [{"secstruct": "...", "type": "..."}],
  "folder": "EternaFold",
  "constraints": [{"name": "MUTATION", "args": [5], "hard": true}],
  "soft_constraints": false
}
```

O fixture `fixtures/synthetic_basic.json` é explicitamente sintético; não é payload do serviço. `src/eterna_validate.c` aceita campos brutos e sintetiza sequência toda `A` se `beginseq` estiver ausente, como `Puzzle.getBeginningSequence` para alvo simples sem caudas. O executável verifica sintaxe, comprimento, travas e `MUTATION`/`MINMUTATION`. Alvo especial, caudas e barcode tornam a cobertura parcial. O report não calcula folding, score nem elegibilidade final.

Para o próximo caso real, preserve os campos do puzzle e as opções que alteram o alvo. Não expandir para anti-alvo, oligos, pseudonós, scripts ou experimental antes da equivalência do primeiro puzzle secundário simples. Não usar `shift_limit` como orçamento até entender sua semântica completa.

## Critérios de paridade

Antes de chamar o solver de compatível, comparar em fixtures fornecidos pelo usuário:

- sequência inicial reconstruída;
- transformação para cada estado e vetor de pares do alvo;
- resultado por constraint, incluindo hard/soft;
- folder e métricas locais para uma mesma sequência;
- `local_submit_eligible` versus validação local do Eterna.

O comparador `--reference` compara o contador de mutações e o resultado agregado de constraints de mutação registrado manualmente na interface. `fixtures/synthetic_expected_display.json` testa somente o harness e é sintético. **Nenhum fixture real ou avaliação exibida do Eterna está na captura atual**, portanto ainda não há prova de paridade. Folding/score/sucesso dependem de reproduzir o folder.

## Viabilidade C e dependências

O núcleo combinatório cabe em C99/C11 sem infraestrutura especial. O gargalo real é reproduzir engines e scripts do Eterna, não representar ou enumerar sequências. Para fidelidade ampla, é preciso escolher quais engines são necessários e obter implementações/dados compatíveis. Não incluir Julia, IA generativa ou automação de navegador na arquitetura mínima.

## Resposta operacional

**Com os mesmos dados fornecidos pelo Eterna, já é possível** parsear uma estrutura mínima Basic/Challenge e verificar sequência, tamanho, travas e restrições de mutação. **Ainda não é possível afirmar equivalência de solução:** não há fixture real, folder Eterna reproduzido em C ou paridade de folding. O mecanismo permitido de submissão standalone também é desconhecido e está desativado. Próximo passo: capturar pelo navegador um Basic curto sem caudas, barcode ou constraints especializadas, registrar a avaliação visível e comparar antes de instalar um gerador.

## Atualização da PoC

`src/eterna_solve.c` agora implementa decomposição de dot-bracket simples, domínios de seis tipos de pares, montagem guiada por locks e `MUTATION`/`MINMUTATION`, chamada opcional a `RNAfold` e reparo local por conflitos. Consulte [ARQUITETURA_MINIMA.md](ARQUITETURA_MINIMA.md) para o mapa dos 19 scripts, dependências dinâmicas, licenças e medições. A validação física e o caso real 11098074 continuam pendentes porque não há binário ViennaRNA nem payload `data.puzzle` nesta execução.

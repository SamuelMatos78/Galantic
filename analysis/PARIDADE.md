# Harness de paridade da avaliação visível

## Estado

**CONFIRMADO:** o executável pode comparar campos determinísticos registrados na barra de constraints do Eterna. **DESCONHECIDO:** não há fixture real nem observação da interface para este diretório. Portanto, a comparação executada com os arquivos `synthetic_*` valida o harness, não a compatibilidade com o Eterna.

O comparador suporta por enquanto:

- `mutation_count`: número de bases diferentes de `beginseq`;
- `mutation_constraints_satisfied`: resultado agregado de constraints locais `MUTATION`/`MINMUTATION`.

No bundle minificado, a classe base `TW.evaluate` calcula a diferença entre sequência corrente e `Puzzle.getBeginningSequence`; as subclasses `EW` e `PW` são registradas como `MUTATION` e `MINMUTATION`. `getConstraintBoxConfig` mostra o número e o limite. O folder, folding, score, `SHAPE`, aceitação pelo servidor e status de missão não são comparados.

## Teste do harness sintético

```sh
make
./build/eterna-validate fixtures/synthetic_basic.json GUAAAUAC \
  --reference fixtures/synthetic_expected_display.json
```

O resultado esperado em `eterna_display_parity.status` é `PASS_HARNESS_ONLY`. A referência é uma expectativa criada para testar o comparador e **não foi capturada no Eterna**.

## Comparação futura com observação real

1. Capture o payload pelo procedimento em [CAPTURA.md](CAPTURA.md), sem copiar headers ou credenciais.
2. Abra o puzzle no cliente oficial, aplique exatamente a sequência candidata e registre `nid`, sequência e valores da constraint de mutação que a interface mostra.
3. Crie localmente um arquivo de referência como este, substituindo os dados por observações reais:

```json
{
  "_reference_kind": "MANUAL_ETERNA_DISPLAY",
  "puzzle_id": "ID observado",
  "candidate": "SEQUENCIA observada",
  "displayed_evaluation": {
    "mutation_count": 2,
    "mutation_constraints_satisfied": true
  }
}
```

4. Rode `build/eterna-validate PUZZLE.json SEQUENCIA --reference DISPLAY.json` e exija `PASS_SUPPORTED_FIELDS_ONLY`.

Esse status significa paridade somente nos campos suportados e registrados. Ele não prova `SHAPE`, score, sucesso do puzzle ou aceitação do servidor. Não submeta para produzir uma referência. Para paridade integral é necessário o mesmo folder/modelo e um puzzle simples real; essa fixture ainda não existe.

# Ações do jogador

As referências abaixo apontam para `files[17]` (`main.cec8f11d0604bd505198.js`) em `dataEternal/eterna-javascript.json`; o bundle preserva os métodos e rótulos indicados. **CONFIRMADO** = comportamento explícito. Custo de mutação não é custo por ação: só há limite quando uma constraint do puzzle o define.

| Ação | Parâmetros e pré-condições | Efeito e custo | Código/funções |
|---|---|---|---|
| **CONFIRMADO** — Pintar uma base | Índice da base e uma de `A/U/G/C`; base precisa estar editável e destravada. Teclas 1–4 selecionam a base. | Troca a base selecionada; sequência/folding é recalculada. Sem custo genérico; conta contra `MUTATION` quando muda em relação ao começo. | `Pose.onBaseMouseDown`, `Pose.onBaseMouseMove`, `Pose.doneColoring`; paleta (`_targets`). |
| **CONFIRMADO** — Fixar par AU, GU ou GC | Índice de uma base pareada e tipo desejado; o par precisa existir e ambas as bases devem estar destravadas. Teclas Q/W/E selecionam AU/GU/GC. | Escreve o par complementar no par de índices correspondente. Sem custo genérico. | `Pose.onBaseMouseDown` / `onBaseMouseMove`; cores `AU_PAIR`, `GU_PAIR`, `GC_PAIR`. |
| **CONFIRMADO** — Trocar bases pareadas | Índice de uma base que já esteja pareada; ambas destravadas. Ferramenta “Swap”. | Inverte os nucleotídeos entre os dois índices; não troca a estrutura-alvo. Sem custo genérico. | `Pose.onBaseMouseDown`; botão `swapPair` (`fM`). |
| **CONFIRMADO** — Mudar entre Target/Natural/Estimate | Selecionar modo; Estimate depende de disponibilidade de dados/engine. Barra de espaço alterna modos. | Muda como o folding/estrutura é mostrado, não diretamente a sequência. O motor pode recalcular. | `YD`/`XD`/`KD`, `poseEditByTarget`, `updateScore`. |
| **CONFIRMADO** — Trocar estado-alvo | Índice de estado disponível em puzzle multiestado. | Muda qual alvo/condição está em foco; não altera o candidato por si só. | `changeTarget`, `poseTargetIndex`, `stateToggle`. |
| **CONFIRMADO** — Selecionar folder/motor | Nome de folder compatível com condições do alvo. | Altera o motor usado para calcular folding e métricas. Não altera a sequência por si só. | `onChangeFolder`, `Puzzle.canUseFolder`, `folderForState`. |
| **CONFIRMADO** — Randomize bases / selecionar biblioteca | Índices selecionados; há variantes com boosters e condições de randomização. | Marca bases selecionadas para randomização/ferramentas de biblioteca; a seleção pode compor `selected-nts` na submissão Experimental. A captura não prova que o simples clique sorteie imediatamente a sequência. | botão `randomizeBases` (`pM`), `toggleLibrarySelection`, constraint `NTSELECTED`. |
| **CONFIRMADO** — Magic Glue / design struct | Região clicada; tecla Alt ou ferramenta `magicGlue`; só onde permitido pela configuração do puzzle. | Altera a estrutura de design forçada (áreas roxas), não é uma mutação de base. | `toggleDesignStruct`, `Pose.onBaseMouseDown`; botão `magicGlue` (`yM`). |
| **CONFIRMADO** — Booster e paint tools dinâmicas | Booster presente e habilitado no puzzle; parâmetros definidos por `ui-specs`/`boosters`. | Ação varia por booster/script. Pode alterar sequência ou estado de design; não há custo universal verificável. | botão `boosters` (`vM`), `setupDynamicPaintTools`, `onPaint`/`onPainting`. **DESCONHECIDO** quanto a cada custo/efeito concreto sem a configuração do puzzle. |
| **CONFIRMADO** — Stamp T-loop A/B | Índice alvo e ferramenta correspondente; habilitada em puzzles que exponham `showStampTLoop`. | Define a posição da estampagem; operação efetiva segue as regras de T-loop do puzzle/ferramenta. | `stampTLoopA`/`stampTLoopB` (`bM`, `gM`), tratamento de `lastStamp`. **DESCONHECIDO** quanto a custo específico. |
| **CONFIRMADO** — Freeze/resumir folding | Alternar Freeze. | Suspende/retoma cálculos do folder; não muda sequência. | botão `freeze` (`lM`), `setToFrozenMode`. |
| **CONFIRMADO** — Undo / Redo | Histórico local existente. | Desfaz/refaz um bloco local de sequência/estado. Sem custo genérico. | botões `undo`/`redo` (`hM`, `dM`), undo stacks. |
| **CONFIRMADO** — Reset | Confirmar a caixa de diálogo. | Limpa o undo/autosave e recria o modo de edição com estado inicial. Não submete. | `showResetPrompt`, `resetAutosaveData`. |
| **CONFIRMADO** — Autosave local | Automático conforme o estado é editado; recuperação depende do modo e do puzzle. | Persiste estado de trabalho no armazenamento local do cliente; não cria solução no perfil. | `saveData`, `loadSavedData`, `sv.saveManager`. |
| **CONFIRMADO** — Ver soluções e RNA Specs | Abrir navegador de designs ou painel de especificações. | Leitura; não altera sequência. | `openDesignBrowserForOurPuzzle`, `showSpec`; botões `solutions`, `spec`. |
| **CONFIRMADO** — Copiar/colar sequência | Conteúdo de sequência; colagem passa pelas verificações do editor. | Exporta/importa sequência no estado local; travas e restrições continuam relevantes. | `showCopySequenceDialog`, ações `copy`/`paste`; `setSolutionTargetStructure` para importação de design. |
| **CONFIRMADO** — Marcar bases / anotar | Índices ou intervalos e dados da anotação. | Adiciona marca/anotação à visualização e possivelmente ao campo `annotations`; não é uma mutação de RNA. | `baseMarked`, `annotationModeActive`, `setAnnotationRanges`, `submitCurrentPose`. |
| **CONFIRMADO** — Submeter puzzle Experimental | Estar em modo Experimental; preencher título/comentário e eventuais dados solicitados; constraints e validações locais devem passar ou pedir confirmação. | Envia contribuição de design com fold data, melting point, annotations e `selected-nts`. Não comprova síntese. | `submitCurrentPose`, `prepareForExperimentalPuzzleSubmission`, `doExperimentalPuzzleSubmission`, `submitSolution`. |
| **CONFIRMADO** — Submeter solução comum | Não é um clique disponível no toolbar do modo comum nesta captura. Ao satisfazer constraints e concluir script, o cliente pode submeter automaticamente. | Envia sequência e métricas; aceitação depende da resposta do servidor. | `updateScore`, `submitCurrentPose`, `submitSolution`. |

## Ações de desenvolvimento excluídas

**CONFIRMADO.** `addBase`, `addPair`, `delete`, `lock`, `molecule` e `upload3D` são botões montados para `PUZZLEMAKER`/modo autor (`setupButtons`), assim como o envio de puzzle (`submitPuzzle`). Não são ferramentas gerais para resolver um puzzle e não devem virar operações do solucionador. Ajustes de layout Move/Rotate/Flip e `snapToGrid` também são visuais, não mudam a sequência-alvo.

## Limites conhecidos

- Índice, base complementar e estado de travamento determinam se edições são possíveis.
- A constraint pode limitar mutações, bases selecionadas, composição, estruturas e tempo; o jogo não cobra uma unidade por clique.
- A tela exibe vagas de solução por rodada via `numSubmissions`; isso é distinto do limite de mutações.
- Efeitos/custos de boosters e scripts variam pelo puzzle. O cliente captura o mecanismo, mas não substitui os dados de configuração específicos.

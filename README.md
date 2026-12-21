# Galantic

**English** · [Português (Brasil)](README.pt-BR.md)

Galantic is a local C project for experimenting with RNA structure puzzles from [Eterna](https://eternagame.org/). It asks an engineering question: how much progress can a program make on a large combinatorial problem with a limited compute budget and no remote solver?

Galantic grew out of [Derisor](https://github.com/SamuelMatos78/Derisor), a Balatro decision engine. The common idea is to make a large search problem tractable by working with smaller pieces and measuring where the program spends its time. In Galantic, the C engine reports its search results separately from the structure predicted by ViennaRNA. Long runs can retain progress locally, and a run that reaches its budget is reported as incomplete, not as proof that the puzzle has no solution.

## Reading a result

- **Partial match:** F1 measures agreement between the predicted and target sets of base pairs. A high score is not the same as matching every pair.
- **Local match:** The predicted structure matches the target and meets the puzzle rules implemented by the local model. Rules the model does not support remain unresolved.
- **Official acceptance:** Separate from a local result. A local match is not an acceptance by Eterna, and a computational prediction is not experimental validation.

## Historical results

| Measurement | Reported result |
| --- | --- |
| Assembly time on Eterna puzzle 5823971 | **7.640 s → 3.839 s** (about 50% less time for this stage); the compared candidates and folding histories were unchanged. |
| Partial match on Eterna puzzle 5701158 | **F1 0.92308**; 60 target pairs matched and 10 were missing. This was not a solved puzzle. |

These are historical observations from the repository's November 24, 2026 report, not new measurements or a general speedup claim. Assembly time is not end-to-end runtime.

## Repository layout and reproducibility

- `src/`: C engine and result reporting.
- `fixtures/`: small synthetic examples included in the repository.
- `tests/`: unit tests and integration checks. Some integration checks skip when the local puzzle data is absent.
- `Makefile`: defines a C11 build using `make`, `pkg-config`, and `json-c`. The integration and benchmark tooling also uses Python 3; computational structure checks depend on ViennaRNA.

The historical puzzle inputs and run results are not bundled. Public fixtures document expected behavior but do not reproduce the historical corpus benchmarks by themselves.

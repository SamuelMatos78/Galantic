# Biblioteca GLB v1 / modelo de componentes v1

Formato binário próprio, little-endian, independente de ponteiros, padding e endianness da máquina. Encoder e decoder operam byte a byte. Sem compressão com perda, quantização de energia ou serialização de structs C.

## Arquivo

| Offset | Bytes | Campo |
|---|---:|---|
| 0 | 8 | Assinatura ASCII `GLNTLIB1` |
| 8 | 4 | Versão de formato = 1 |
| 12 | 4 | Versão do modelo de componentes = 1 |
| 16 | 4 | Modelo físico = 0: regras de sequência, sem energias armazenadas |
| 20 | 4 | Tamanho do cabeçalho = 128 |
| 24 | 4 | Número de registros |
| 28 | 4 | Tamanho de registro = 16 |
| 32 | 8 | Tamanho exato do arquivo |
| 40 | 8 | Orçamento máximo configurado, incluindo cabeçalho/índice |
| 48 | 64 | Oito entradas de índice: início u32 + contagem u32 por tipo |
| 112 | 4 | CRC32 de todo o arquivo, com estes quatro bytes tratados como zero |
| 116 | 4 | Flags = 1: regras sem perda |
| 120 | 8 | Reservado, zero |
| 128 | 16 × N | Registros, ordenados por tipo e ID |

CRC32 usa polinômio refletido `0xedb88320`, início/final XOR `0xffffffff`, compatível com `zlib.crc32`. É verificação de corrupção acidental, sem autenticação criptográfica.

Tipos: ROOT=0 (bucket vazio), UNPAIRED_REGION=1, STEM=2, HAIRPIN=3, BULGE=4, INTERNAL_LOOP=5, MULTILOOP=6, EXTERNAL_REGION=7. Inícios são índices de registros, não ponteiros. Os buckets devem cobrir o arquivo sem lacunas ou sobreposição.

## Registro de 16 bytes

| Offset | Bytes | Campo |
|---|---:|---|
| 0 | 1 | Tipo |
| 1 | 1 | Política |
| 2 | 1 | Semente do par preferido |
| 3 | 1 | Permutação de quatro bases em 2 bits por base |
| 4 | 1 | Domínio de bases, nibble baixo: A=1/U=2/G=4/C=8 |
| 5 | 1 | Domínio de seis pares: GC, CG, AU, UA, GU, UG |
| 6 | 1 | Modelo de interface = 1, fechamento canônico orientado |
| 7 | 1 | Reservado zero |
| 8 | 2 | Mínimo de posições próprias |
| 10 | 2 | Máximo de posições próprias |
| 12 | 4 | ID estável da regra |

No modelo v1: domínio=15, pares=63, máximo=512. STEM tem mínimo=2, ordem=0, semente=0..5 e política=0..2. Os demais têm mínimo=0, semente=0, uma das 24 permutações e política=0..1. Cada base definida na permutação usa códigos A=0/U=1/G=2/C=3; a primeira ocupa os dois bits baixos. Os comprimentos são de posições próprias, não do intervalo inteiro da subárvore; uma haste de quatro pares possui comprimento 8.

ID = `type*1000 + policy*100 + seed*24 + order`. Para os valores v1 esse identificador é injetivo. Os campos canônicos são validados para impedir aliases de cache entre registros com mesmo ID e parâmetros diferentes.

As três políticas de STEM são uniforme, orientação alternada e ciclo de pares. As outras políticas são blocos e ciclos segundo a permutação. A representação retém as diferenças de preferência que podem importar em domínios/composições futuros. Domínios/fechamentos do puzzle filtram as regras e sua instanciação; não se promete preservar todas as sequências possíveis numa fronteira limitada.

O leitor verifica assinatura, versões, modelo físico, tamanho, orçamento, CRC, flags, reservas, índice, campos de cada regra, ID canônico e duplicatas. Alterações de modelo incompatíveis são rejeitadas, inclusive com CRC recalculado. Um descritor válido reconstrói integralmente a família parametrizada; não representa uma sequência concreta escondida.

## Evolução compatível da instanciação

O catálogo persistente continua exatamente nos 306 descritores v1. Os campos e
seus significados não mudaram: o leitor v4 aceita arquivos gerados pela fábrica
atual, e reconstruir com o mesmo orçamento reproduz os mesmos bytes.

A diversidade adicional é gerada em memória pelo solver, depois das regras
persistentes: preferências por extremidades/interior da haste, classes GNRA,
UNCG e CUUG para hairpins de quatro bases e ordens dependentes dos segmentos de
loops/junções. Essas regras usam o comprimento e as interfaces reais; não são
novos valores de `policy` no arquivo. Não há geometria tridimensional persistida.

Na falta de uma instanciação compatível para determinado estado de entrada, o
CSP local constrói a peça a partir dos domínios, sem consultar templates. Também
funciona com uma GLB vazia válida de 128 bytes. Cada atribuição é propagada no
puzzle parcial inteiro, incluindo quotas de bases, mutações e pares orientados.
Há retrocesso e múltiplas saídas limitadas por orçamento; falha limitada não é
prova de impossibilidade.

`--glb-mode legacy|fallback|expanded` controla essas extensões; o padrão é
`expanded`. `legacy` mantém o fluxo antigo; `fallback` acrescenta somente a
recuperação de lacunas. `--local-candidates` (padrão 8, faixa 1..64) limita as
saídas por entrada; `--local-nodes` (padrão 4096, faixa 1..1000000) limita o total
de nós CSP por entrada, compartilhado pelas tentativas locais. As seis famílias
paramétricas são amostradas em ordem fixa. `--no-instantiation-cache` fornece a
ablação de reutilização sem alterar a ordem de propostas.

As inserções legadas, inclusive aliases e candidatos já expulsos, são
reproduzidas na ordem original. A equivalência de preferências pode excluir
valores já impossíveis nos domínios do puzzle, mas compara a **ordem inteira**
das alternativas restantes. Cálculos equivalentes reutilizam a construção antes
da energia; pontuação e inserção são repetidas. O cache de instanciações tem
limite de 4 MiB e é desabilitado quando a tabela não cabe.

As famílias novas, por sua vez, só inserem sequências diferentes de **todas** as
saídas legadas do mesmo estado, incluindo as que saíram da fronteira. Até 4 MiB
de strings das posições próprias permitem essa comparação exata; acima disso,
as instanciações necessárias são reconstruídas, sem eliminar por hash.
Nenhuma tabela é persistida ou reutilizada entre puzzles. As duas áreas de
scratch são limites independentes; não limitam a memória total do solver.

A ordem do solver, o comparador físico, o reparador de conflitos e a política
Pareto da fronteira permanecem os mesmos. Candidatos novos podem mudar o que a
fronteira retém e melhorar ou piorar o F1 com orçamento fixo. Veja implementação,
validação e medições em [EVOLUCAO_GLB.md](EVOLUCAO_GLB.md).

## Geração, seleção e orçamento

```bash
./build/galantic-library build --max-size 512MiB --memory-budget 2GiB \
  --time-budget 10 --max-components 1000 --strategy coverage --output data/galantic.glb
./build/galantic-library update --max-size 128MiB --output data/galantic.glb
./build/galantic-library inspect data/galantic.glb
./build/galantic-library verify data/galantic.glb
```

BUILD também serve para reconstrução completa e substituição atômica. UPDATE aceita `--input` para preservar a origem em outro caminho. Os limites de componentes/variantes referem-se às regras retidas; `--max-variants` é alias de `--max-components`. `--out` salva o relatório JSON. Unidades: bytes inteiros, KiB, MiB, GiB; prazo em segundos inteiros. Zero em limites opcionais de tempo/memória significa desabilitado; zero em máximo de componentes gera biblioteca vazia válida.

A seleção maximiza cobertura lexicográfica mensurável: representar um tipo ausente, depois uma política ausente, depois ordens/interfaces preferidas adicionais. Como todo registro custa 16 bytes, o catálogo é intercalado por tipo e rodada de política/ordem. Com 144 bytes cabe uma regra; com 240 bytes cabe a primeira regra de cada tipo; com 5.024 cabem as 306. Não se atribui frequência de reutilização sem benchmarks e não se inventa um valor físico para as famílias.

O custo exato é `128 + 16*N`. A contagem é limitada antes da escrita por `floor((max_size-128)/16)`. Orçamento menor que 128 é recusado sem alterar um arquivo anterior. Ao esgotar o catálogo, o espaço extra fica livre: 16, 128 e 512 MiB geram o mesmo conjunto v1. A cobertura cresce no intervalo em que ainda existem regras úteis ausentes. Não há benefício alegado para reservar 512 MiB nesta versão.

O arquivo temporário é criado no mesmo diretório, escrito por completo, sincronizado e validado antes de `rename`; o diretório também é sincronizado. Antes do rename, falhas preservam o arquivo anterior. Não há lock entre fábricas concorrentes: duas escritas válidas podem competir e a última substituição vence. Depois de um rename bem-sucedido, uma falha de sincronização do diretório pode reportar erro apesar de já existir uma biblioteca nova e válida. Em nenhum desses casos a fábrica publica um arquivo parcialmente escrito.

UPDATE reavalia a seleção da união compatível de regras v1 e reescreve o pequeno arquivo atomicamente; não faz append de redundâncias. O catálogo persistente atual já contém todas as regras v1 válidas; as novas famílias são regras de instanciação em memória, descritas acima. Reescrever ~5 KiB é mais simples que manter um log incremental; isso é a estratégia implementada, não uma promessa de atualização parcial de bibliotecas gigantes.

O orçamento opcional de memória aplica `RLIMIT_AS` no Linux, um limite conservador de espaço virtual, e o relatório mede RSS máximo pelo sistema operacional. Não é apenas um limite de buffers. O prazo de geração é cooperativo; verificação de integridade e salvamento atômico sempre terminam para preservar o artefato. O catálogo finito é barato e seu exame precede a retenção; não se oferece um prazo rígido para I/O do sistema de arquivos.

## Acesso e compressão

O montador usa mmap read-only, sem carregar uma cópia descomprimida do arquivo. A abertura faz uma passagem de integridade/semântica sobre o arquivo, custo linear deliberado. Cada decisão acessa somente o bucket de seu tipo, com no máximo 48 regras (18 em STEM), e filtra comprimento, domínio e interface. Composição e energia não são tabeladas nas regras genéricas: dependem da instanciação e são propagadas no puzzle. Não há índice fictício de energia/composição que contenha valores desconhecidos.

`--cache-size` limita em bytes um cache FIFO opcional de descritores decodificados; por padrão fica desabilitado. O arquivo mapeado não é contabilizado nesse cache. O custo de decisão não cresce com uma enumeração de sequências concretas; a v1 deliberadamente não suporta ampliar o arquivo com milhares de variantes redundantes. Escalar o catálogo para novos tipos de registro exigirá uma nova versão/índices apropriados, não um scan global escondido.

A compressão principal é semântica: uma regra guarda topologia/interface implícita no tipo, comprimento parametrizado, uma ordem em 2 bits e domínios em bitmasks, em vez de todas as sequências que pode instanciar. Não se estima o número de sequências “economizadas”. Para uma taxa reproduzível, INSPECT mede os bytes de uma referência JSON compacta: array de descritores decodificados com campos, nessa ordem, `id,type,policy,seed,order_2bit,domain,pair_mask,interface_model,min_length,max_length`. O tamanho da referência não inclui cabeçalho JSON; o denominador inclui **todo** o binário. A taxa mede esta codificação versus JSON, não um suposto ganho contra 4^N.

Não há blocos genéricos comprimidos, DAG de componentes compostos ou estruturas aprendidas de benchmarks nessa versão. Evitar dados redundantes antes de armazená-los explica por que a biblioteca inicial é pequena. O formato diferencia famílias persistentes, instâncias do puzzle, variantes temporárias e resultados físicos locais; estes últimos não são reutilizados fora das condições de cálculo.

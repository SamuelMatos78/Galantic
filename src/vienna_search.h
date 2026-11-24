#ifndef GALANTIC_VIENNA_SEARCH_H
#define GALANTIC_VIENNA_SEARCH_H

#include "galantic.h"

typedef struct {
    int folds, target_evals, cache_hits;
    int start_gap, best_gap;
    double start_f1;
    bool ok;
    double elapsed_ms;
} ViennaSearch;

typedef struct {
    int folds, checked_regions;
    int left, right, min_gap, assignments;
    bool proved, failed;
    char sequence[17], rival[17];
    double elapsed_ms;
} ViennaMotif;

const char *vienna_search_version(void);
ViennaSearch vienna_gap_search(const Puzzle *p,const Structure *target,const char *seed,
                               int budget,uint64_t rng,Construction *out,Fold *fold);
ViennaMotif vienna_motif_check(const Puzzle *p,const Structure *target,int budget);

#endif

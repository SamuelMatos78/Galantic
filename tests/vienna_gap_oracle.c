#include <math.h>
#include <ViennaRNA/fold_compound.h>
#include <ViennaRNA/eval/structures.h>
#include <ViennaRNA/mfe/global.h>

float evaluate_target(const char *seq, const char *target) {
    vrna_fold_compound_t *fc = vrna_fold_compound(seq, NULL, VRNA_OPTION_EVAL_ONLY);
    if (!fc)
        return NAN;
    float result = vrna_eval_structure(fc, target);
    vrna_fold_compound_free(fc);
    return result;
}

float fold_unconstrained(const char *seq, char *structure) {
    vrna_fold_compound_t *fc = vrna_fold_compound(seq, NULL, VRNA_OPTION_MFE);
    if (!fc)
        return NAN;
    float result = vrna_mfe(fc, structure);
    vrna_fold_compound_free(fc);
    return result;
}

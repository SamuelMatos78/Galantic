#include "research.h"
#include "systematic.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void puzzle(Puzzle *p, const char *target) {
    memset(p, 0, sizeof(*p));
    strcpy(p->target, target);
    p->n = (int)strlen(target);
    p->mut_max = p->n;
    memset(p->initial, 'A', (size_t)p->n);
    memset(p->locks, 'o', (size_t)p->n);
    memset(p->domains, 15, (size_t)p->n);
    for (int b = 0; b < 4; b++)
        p->max[b] = p->n;
    for (int b = 0; b < 3; b++)
        p->pair_max[b] = p->n / 2;
    p->unsupported = json_object_new_array();
}
static void sequence(const Structure *s, char *seq, bool reverse) {
    memset(seq, 'A', (size_t)s->n);
    seq[s->n] = 0;
    for (int i = 0; i < s->n; i++)
        if (s->partner[i] > i) {
            seq[i] = reverse ? 'U' : 'A';
            seq[s->partner[i]] = reverse ? 'A' : 'U';
        }
}
static Fold local_fold(const Structure *s, int stem) {
    Fold f = {.ok = true, .energy = -1};
    memset(f.structure, '.', (size_t)s->n);
    f.structure[s->n] = 0;
    const Component *n = &s->nodes[stem];
    for (int k = 0; k < n->pair_count; k++) {
        f.structure[n->pairs[k].left] = '(';
        f.structure[n->pairs[k].right] = ')';
    }
    return f;
}
int main(void) {
    Research batching = {.packet = 4, .frontier = 32};
    assert(research_batch_cap(&batching, RS_RECOMBINE, 17) == 1);
    assert(research_batch_cap(&batching, RS_CONFLICT, 17) == 4);
    assert(research_batch_cap(&batching, RS_GLB, 0) == 32);

    ResearchCandidate imported_high_risk = {
        .id = 1, .generation = 0, .risk_stems = 1712, .risk_pairs = 5195, .mutations = 131};
    ResearchCandidate imported_low_risk = {
        .id = 2, .generation = 0, .risk_stems = 1607, .risk_pairs = 5021, .mutations = 130};
    ResearchCandidate generated_low_risk = {
        .id = 3, .generation = 1, .risk_stems = 1, .risk_pairs = 1, .mutations = 1};
    assert(research_pending_before(&imported_high_risk, &imported_low_risk));
    assert(research_pending_before(&imported_low_risk, &generated_low_risk));
    assert(!research_pending_before(&generated_low_risk, &imported_high_risk));
    ResearchCandidate same_generation_risk = {
        .id = 5, .generation = 4, .risk_stems = 8, .risk_pairs = 9, .mutations = 3};
    ResearchCandidate same_generation_safer = {
        .id = 6, .generation = 4, .risk_stems = 7, .risk_pairs = 100, .mutations = 4};
    assert(research_pending_before(&same_generation_safer, &same_generation_risk));

    ResearchCandidate energy_low = {.id = 2,
                                    .tp = 8,
                                    .fp = 4,
                                    .complete_stems = 2,
                                    .components = 3,
                                    .f1 = 0.5,
                                    .energy = -10.0,
                                    .target_energy_known = true,
                                    .energy_gap = 17.0};
    ResearchCandidate energy_high = energy_low;
    energy_high.id = 1;
    energy_high.energy_gap = 17.7;
    strcpy(energy_low.target_energy_context, "same-context");
    strcpy(energy_high.target_energy_context, "same-context");
    assert(research_candidate_better(&energy_low, &energy_high));
    energy_high.target_energy_known = false;
    assert(research_candidate_better(&energy_low, &energy_high));
    energy_high.target_energy_known = true;
    strcpy(energy_high.target_energy_context, "other-context");
    assert(research_candidate_better(&energy_high, &energy_low));
    Systematic source_system = {0};
    strcpy(source_system.energy_context, "same-context");
    ResearchCandidate source_candidates[2] = {
        {.id = 1, .status = 1, .f1 = 0.769, .target_energy_known = true, .energy_gap = 17.0},
        {.id = 2, .status = 1, .f1 = 0.288, .target_energy_known = true, .energy_gap = 16.1}};
    strcpy(source_candidates[0].target_energy_context, "same-context");
    strcpy(source_candidates[1].target_energy_context, "same-context");
    Research source_research = {.candidates = source_candidates,
                                .count = 2,
                                .best = 0,
                                .selection = 1,
                                .systematic = &source_system};
    assert(research_conflict_source(&source_research, 0) == 0);
    assert(research_conflict_source(&source_research, 1) == 1);
    assert(research_recombination_source(&source_research, 0) == 0);
    assert(research_recombination_source(&source_research, 3) == 1);
    source_candidates[1].energy_gap = 16.6;
    assert(research_conflict_source(&source_research, 1) == 1);
    source_candidates[1].energy_gap = 16.9;
    assert(research_conflict_source(&source_research, 1) == 1);
    source_candidates[1].energy_gap = 16.95;
    assert(research_conflict_source(&source_research, 1) == 0);
    source_candidates[1].energy_gap = 16.96;
    assert(research_conflict_source(&source_research, 1) == 0);
    source_candidates[1].energy_gap = 16.1;
    strcpy(source_candidates[1].target_energy_context, "other-context");
    assert(research_conflict_source(&source_research, 1) == 0);

    const char *target = "(((...)))..((...))";
    Puzzle p;
    puzzle(&p, target);
    Structure s;
    char error[512];
    assert(structure_parse(&s, target, error, sizeof(error)));
    Library l;
    assert(library_open(&l, "data/galantic.glb", 0, error, sizeof(error)));
    Research r = {.p = &p,
                  .s = &s,
                  .library = &l,
                  .capacity = 32,
                  .job_capacity = 128,
                  .history_capacity = 80,
                  .best = -1,
                  .frontier = 8,
                  .packet = 4,
                  .seed = 7,
                  .node_budget = 10000,
                  .state_limit = 8 * 1024 * 1024};
    r.candidates = gl_alloc(32 * sizeof(*r.candidates));
    r.jobs = gl_alloc(128 * sizeof(*r.jobs));
    r.history = gl_alloc(80 * sizeof(*r.history));
    r.context = strdup("unit-context");
    research_hex(research_hash(r.context, strlen(r.context)), r.context_hash);
    int stems[2], ns = 0;
    for (int id = 1; id < s.count; id++)
        if (s.nodes[id].type == STEM)
            stems[ns++] = id;
    assert(ns == 2);
    char a[GL_MAX + 1], b[GL_MAX + 1];
    sequence(&s, a, false);
    strcpy(b, a);
    for (int k = 0; k < s.nodes[stems[1]].pair_count; k++) {
        Pair q = s.nodes[stems[1]].pairs[k];
        b[q.left] = 'U';
        b[q.right] = 'A';
    }
    assert(research_admit(&r, a, RS_GLB, 0, 0) == 0);
    assert(research_admit(&r, b, RS_CSP, 0, 0) == 1);
    assert(research_admit(&r, a, RS_MUTATE, 0, 0) < 0 && r.count == 2 && r.duplicates == 1);
    assert(r.arms[RS_GLB].accepted == 1 && r.arms[RS_GLB].proposed == 1);
    assert(r.arms[RS_CSP].accepted == 1 && r.arms[RS_CSP].proposed == 1);
    assert(r.arms[RS_MUTATE].duplicate_proposals == 1 && r.arms[RS_MUTATE].proposed == 1);
    assert(r.candidates[0].origins_mask & 1 << RS_MUTATE);
    Fold fa = local_fold(&s, stems[0]), fb = local_fold(&s, stems[1]);
    for (int i = 0; i < 2; i++) {
        r.candidates[i].status = 1;
        r.candidates[i].attempts = 1;
        r.candidates[i].attempt_results[0] = 1;
    }
    assert(research_diagnose(&s, &r.candidates[0], &fa));
    assert(research_diagnose(&s, &r.candidates[1], &fb));
    r.best = 0;
    r.folds = r.successful = 2;
    assert(r.candidates[0].f1 > r.candidates[1].f1);
    assert(r.candidates[1].complete_stems == 1);
    assert(research_pair_distance(&r.candidates[0], &r.candidates[1], s.n) == 5);
    struct json_object *pop = research_populations_json(&r), *specialists = NULL;
    assert(json_object_object_get_ex(pop, "component_specialists", &specialists));
    bool found = false;
    for (size_t k = 0; k < json_object_array_length(specialists); k++) {
        struct json_object *v = json_object_array_get_idx(specialists, k), *node = NULL, *id = NULL;
        json_object_object_get_ex(v, "component", &node);
        json_object_object_get_ex(v, "candidate", &id);
        if (json_object_get_int(node) == stems[1]) {
            assert(json_object_get_int(id) == 2);
            found = true;
        }
    }
    assert(found);
    json_object_put(pop);
    Construction out[8];
    int count = research_generate(&r, RS_RECOMBINE, 1, 2, 0, out, 4);
    assert(count > 0 && r.recombinations > 0);
    int layer;
    assert(research_validate(&p, &s, out[0].seq, &layer));
    for (int k = 0; k < s.nodes[stems[1]].count; k++) {
        int pos = s.nodes[stems[1]].positions[k];
        assert(out[0].seq[pos] == b[pos]);
    }
    for (int k = 0; k < s.nodes[stems[0]].count; k++) {
        int pos = s.nodes[stems[0]].positions[k];
        assert(out[0].seq[pos] == a[pos]);
    }
    assert(research_admit(&r, out[0].seq, RS_RECOMBINE, 1, 2) <
           0); /* exact donor sequence reused, never refolded */
    Construction seed = {0};
    strcpy(seed.seq, a);
    bool mutable[GL_MAX] = {0};
    Pair q = s.nodes[stems[1]].pairs[0];
    mutable[q.left] = true;
    uint64_t nodes = 0, pruned = 0;
    count =
        research_repair(&p, &s, &seed, NULL, mutable, (Pair){-1, -1}, 41, 1000, out, 4, &nodes, &pruned);
    assert(count > 1);
    for (int k = 0; k < count; k++) {
        assert(research_validate(&p, &s, out[k].seq, &layer));
        for (int j = 0; j < s.nodes[stems[0]].count; j++) {
            int pos = s.nodes[stems[0]].positions[j];
            assert(out[k].seq[pos] == a[pos]);
        }
    }
    nodes = pruned = 0;
    assert(
        !research_repair(&p, &s, &seed, NULL, mutable, (Pair){-1, -1}, 41, 1, out, 4, &nodes, &pruned));
    assert(nodes == 1);
    /* Engine C enumerates singles and coupled groups of missing helices. */
    Puzzle p3;
    puzzle(&p3, "(((...)))..((...))..(((...)))");
    Structure s3;
    assert(structure_parse(&s3, p3.target, error, sizeof(error)));
    Research grouped = {.p = &p3, .s = &s3, .systematic = (void *)1,
                        .seed = 17, .node_budget = 10000};
    ResearchCandidate incomplete = {.status = 1};
    sequence(&s3, incomplete.seq, false);
    Fold all_unpaired = {.ok = true, .energy = 0};
    memset(all_unpaired.structure, '.', (size_t)s3.n);
    all_unpaired.structure[s3.n] = 0;
    assert(research_diagnose(&s3, &incomplete, &all_unpaired));
    grouped.candidates = &incomplete;
    grouped.count = 1;
    int target_stem_count = 0, target_stems[3];
    for (int id = 1; id < s3.count; id++)
        if (s3.nodes[id].type == STEM)
            target_stems[target_stem_count++] = id;
    assert(target_stem_count == 3 && incomplete.complete_stems == 0);
    int recombine_first = research_recombination_component(&grouped, 1, 0);
    int recombine_second = research_recombination_component(&grouped, 1, 1);
    assert(recombine_first > 0 && recombine_second > 0 && recombine_first != recombine_second);
    assert(s3.nodes[recombine_first].type == STEM && s3.nodes[recombine_second].type == STEM);
    int group_ids[5];
    assert(reverse_group_count(&grouped, &incomplete) == 4);
    assert(reverse_group_select(&grouped, &incomplete, 0, group_ids) == 3);
    assert(reverse_group_select(&grouped, &incomplete, 1, group_ids) == 2);
    assert(reverse_group_select(&grouped, &incomplete, 3, group_ids) == 2);
    assert(reverse_group_select(&grouped, &incomplete, 4, group_ids) == 1);
    int first_group[5];
    assert(reverse_group_select(&grouped, &incomplete, 0, first_group) == 3);
    /* An observed cross-stem MFE contact must prioritize repairing both
     * implicated target helices, without changing systematic coverage. */
    ResearchCandidate coupled = incomplete;
    memset(coupled.predicted, '.', (size_t)s3.n);
    Pair stem_a = s3.nodes[target_stems[0]].pairs[0];
    Pair stem_b = s3.nodes[target_stems[2]].pairs[0];
    assert(s3.owner[stem_a.left] == target_stems[0] && s3.owner[stem_b.right] == target_stems[2]);
    coupled.predicted[stem_a.left] = '(';
    coupled.predicted[stem_b.right] = ')';
    coupled.predicted[s3.n] = 0;
    int coupled_group[5];
    assert(reverse_group_select(&grouped, &coupled, 0, coupled_group) == 3);
    bool has_first = false, has_third = false;
    for (int k = 0; k < 3; k++) {
        has_first |= coupled_group[k] == target_stems[0];
        has_third |= coupled_group[k] == target_stems[2];
    }
    assert(has_first && has_third);
    ResearchCandidate donor = {.status = 1};
    sequence(&s3, donor.seq, true);
    Fold target_fold = {.ok = true, .energy = -1};
    strcpy(target_fold.structure, p3.target);
    assert(research_diagnose(&s3, &donor, &target_fold));
    assert(donor.complete_stems == target_stem_count);
    grouped.candidates = &donor;
    grouped.count = 1;
    Construction grouped_out[4];
    int grouped_count = reverse_candidates(&grouped, &incomplete, 0, grouped_out, 4);
    assert(grouped_count > 0);
    for (int k = 0; k < grouped_count; k++) {
        assert(grouped_out[k].reverse_group_size == 3);
        int distinct = 0;
        for (int j = 0; j < grouped_out[k].reverse_group_size; j++) {
            assert(grouped_out[k].reverse_group[j] == first_group[j]);
            distinct++;
        }
        assert(distinct == 3);
        assert(research_validate(&p3, &s3, grouped_out[k].seq, &layer));
        if (k == 0)
            for (int j = 0; j < grouped_out[k].reverse_group_size; j++)
                for (int z = 0; z < s3.nodes[first_group[j]].count; z++) {
                    int pos = s3.nodes[first_group[j]].positions[z];
                    assert(grouped_out[k].seq[pos] == donor.seq[pos]);
                }
    }

    /* Five coupled missing helices include a real all-five repair hypothesis.
     * The proposal is still revalidated by CSP; it is not a pruning rule. */
    Puzzle p5;
    puzzle(&p5, ".(((...))).(((...))).(((...))).(((...))).(((...))).");
    Structure s5;
    assert(structure_parse(&s5, p5.target, error, sizeof(error)));
    Research grouped5 = {.p = &p5, .s = &s5, .systematic = (void *)1,
                         .seed = 23, .node_budget = 20000};
    ResearchCandidate five_missing = {.status = 1};
    sequence(&s5, five_missing.seq, false);
    Fold none = {.ok = true, .energy = 0};
    memset(none.structure, '.', (size_t)s5.n);
    none.structure[s5.n] = 0;
    assert(research_diagnose(&s5, &five_missing, &none));
    assert(reverse_group_count(&grouped5, &five_missing) == 26);
    int five_ids[5];
    assert(reverse_group_select(&grouped5, &five_missing, 0, five_ids) == 5);
    int four_ids[5];
    assert(reverse_group_select(&grouped5, &five_missing, 1, four_ids) == 4);
    for (int i = 0; i < 5; i++) {
        assert(five_ids[i] > 0 && five_ids[i] < s5.count);
        for (int j = 0; j < i; j++)
            assert(five_ids[i] != five_ids[j]);
    }
    Construction all_five[4];
    int all_five_count = reverse_candidates(&grouped5, &five_missing, 0, all_five, 4);
    assert(all_five_count > 0);
    for (int i = 0; i < all_five_count; i++) {
        assert(all_five[i].reverse_group_size == 5);
        assert(research_validate(&p5, &s5, all_five[i].seq, &layer));
        for (int pos = 0; pos < s5.n; pos++)
            if (s5.partner[pos] < 0)
                assert(all_five[i].seq[pos] == five_missing.seq[pos]);
    }
    ResearchCandidate energy_source = five_missing;
    energy_source.target_energy_known = true;
    Construction energy_moves[4];
    int energy_move_count = reverse_candidates(&grouped5, &energy_source, 3, energy_moves, 4);
    assert(energy_move_count > 0);
    for (int i = 0; i < energy_move_count; i++) {
        assert(research_validate(&p5, &s5, energy_moves[i].seq, &layer));
        int changed = 0;
        for (int pos = 0; pos < s5.n; pos++)
            changed += energy_moves[i].seq[pos] != energy_source.seq[pos];
        assert(changed <= 2);
    }
    Construction coupled_out[4];
    int coupled_count = reverse_candidates(&grouped, &coupled, 0, coupled_out, 4);
    assert(coupled_count > 0);
    for (int k = 0; k < coupled_count; k++) {
        assert(research_validate(&p3, &s3, coupled_out[k].seq, &layer));
        assert(!gl_pair(coupled_out[k].seq[stem_a.left], coupled_out[k].seq[stem_b.right]));
    }
    structure_free(&s3);
    json_object_put(p3.unsupported);
    uint8_t old = p.pair_domains[q.left];
    p.pair_domains[q.left] = 1;
    assert(!research_validate(&p, &s, a, &layer) && layer == 1);
    p.pair_domains[q.left] = old;
    p.locks[s.partner[0]] = 'x';
    assert(!research_validate(&p, &s, a, &layer));
    p.locks[s.partner[0]] = 'o';
    char path[] = "/tmp/galantic-research-unit-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
    unlink(path);
    r.state_path = path;
    r.since_generation = 3;
    r.candidates[1].reverse_group_size = 1;
    r.candidates[1].reverse_group[0] = (uint16_t)stems[1];
    assert(research_checkpoint(&r, error, sizeof(error)));
    Research restored = r;
    restored.candidates = gl_alloc(32 * sizeof(*r.candidates));
    restored.jobs = gl_alloc(128 * sizeof(*r.jobs));
    restored.history = gl_alloc(80 * sizeof(*r.history));
    restored.count = 0;
    restored.best = -1;
    assert(research_load(&restored, error, sizeof(error)));
    assert(restored.count == r.count && restored.folds == 2 && restored.since_generation == 3);
    assert(!memcmp(restored.candidates[1].correct, r.candidates[1].correct,
                   sizeof(r.candidates[1].correct)));
    assert(restored.candidates[1].reverse_group_size == 1 &&
           restored.candidates[1].reverse_group[0] == (uint16_t)stems[1]);
    restored.context = "different-physical-context";
    assert(!research_load(&restored, error, sizeof(error)));
    FILE *f = fopen(path, "ab");
    assert(f);
    fputs("corruption", f);
    fclose(f);
    restored.context = r.context;
    assert(!research_load(&restored, error, sizeof(error)));
    unlink(path);
    free(restored.candidates);
    free(restored.jobs);
    free(restored.history);
    free(r.candidates);
    free(r.jobs);
    free(r.history);
    free(r.context);
    library_close(&l);
    structure_free(&s);
    json_object_put(p.unsupported);
    puts("PASS: lower-F1 specialist retained, structural complementarity, two-strand recombination with "
         "CSP, oriented pairs/locks/quotas, bounded repair, exact dedup, atomic state roundtrip, "
         "context/corruption rejection");
}

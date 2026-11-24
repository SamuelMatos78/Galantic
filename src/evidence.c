#include "systematic.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <errno.h>
#include <ctype.h>
#include <math.h>
static struct json_object *get(struct json_object *o, const char *k) {
    struct json_object *v = NULL;
    json_object_object_get_ex(o, k, &v);
    return v;
}
static const char *str(struct json_object *o, const char *k) {
    const char *s = json_object_get_string(get(o, k));
    return s ? s : "";
}
static struct json_object *read_exact(const char *path, uint64_t limit) {
    struct stat st;
    if (stat(path, &st) || st.st_size < 1 || st.st_size > INT32_MAX || (uint64_t)st.st_size > limit)
        return NULL;
    char *buf = gl_alloc((size_t)st.st_size + 1);
    FILE *f = fopen(path, "rb");
    if (!f) {
        free(buf);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    struct json_tokener *tok = json_tokener_new();
    json_tokener_set_flags(tok, JSON_TOKENER_STRICT);
    struct json_object *o = json_tokener_parse_ex(tok, buf, (int)n);
    size_t end = json_tokener_get_parse_end(tok);
    while (end < n && isspace((unsigned char)buf[end]))
        end++;
    if (n != (size_t)st.st_size || end != n || json_tokener_get_error(tok) != json_tokener_success) {
        if (o)
            json_object_put(o);
        o = NULL;
    }
    json_tokener_free(tok);
    free(buf);
    return o;
}
static bool atomic_json(const char *path, struct json_object *o, uint64_t limit, size_t *written,
                        char *error, size_t cap) {
    const char *data = json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN);
    size_t n = strlen(data);
    if (n > limit) {
        snprintf(error, cap, "physical evidence file exceeds limit");
        return false;
    }
    char *temp = gl_alloc(strlen(path) + 16);
    snprintf(temp, strlen(path) + 16, "%s.tmp.XXXXXX", path);
    int fd = mkstemp(temp);
    bool ok = false;
    if (fd < 0)
        goto done;
    size_t used = 0;
    while (used < n) {
        ssize_t z = write(fd, data + used, n - used);
        if (z < 0 && errno == EINTR)
            continue;
        if (z <= 0)
            goto close_file;
        used += (size_t)z;
    }
    if (fsync(fd))
        goto close_file;
    if (close(fd)) {
        fd = -1;
        goto done;
    }
    fd = -1;
    if (rename(temp, path))
        goto done;
    char *dir = strdup(path), *slash = strrchr(dir, '/');
    if (slash)
        *slash = 0;
    else
        strcpy(dir, ".");
    int dfd = open(dir, O_RDONLY);
    free(dir);
    if (dfd < 0)
        goto done;
    int z = fsync(dfd);
    close(dfd);
    if (z)
        goto done;
    *written = n;
    ok = true;
    goto done;
close_file:
    close(fd);
done:
    if (!ok) {
        unlink(temp);
        snprintf(error, cap, "physical evidence atomic write failed: %s", strerror(errno));
    }
    free(temp);
    return ok;
}
static bool directory(const char *path) {
    if (!mkdir(path, 0700)) {
        /* Persist every new directory entry, including intermediate shards,
         * before a checkpoint may refer to a physical result below it. */
        char *parent = strdup(path), *slash = strrchr(parent, '/');
        if (slash) {
            if (slash == parent)
                slash[1] = 0;
            else
                *slash = 0;
        } else
            strcpy(parent, ".");
        int fd = open(parent, O_RDONLY);
        free(parent);
        if (fd < 0)
            return false;
        int result = fsync(fd);
        close(fd);
        return result == 0;
    }
    if (errno != EEXIST)
        return false;
    struct stat st;
    return !stat(path, &st) && S_ISDIR(st.st_mode);
}
static char *evidence_path(const Research *r, const char *seq, bool create) {
    char encoded[GL_MAX / 2 + 3];
    int used = 0;
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < r->p->n; i += 4) {
        unsigned byte = 0;
        for (int k = 0; k < 4 && i + k < r->p->n; k++)
            byte |= (unsigned)gl_base(seq[i + k]) << (6 - 2 * k);
        encoded[used++] = hex[byte >> 4];
        encoded[used++] = hex[byte & 15];
    }
    encoded[used] = 0;
    char *path = gl_alloc(strlen(r->systematic->evidence_dir) + strlen(encoded) + 48);
    strcpy(path, r->systematic->evidence_dir);
    size_t at = strlen(path);
    path[at++] = '/';
    memcpy(path + at, encoded, 2);
    at += 2;
    path[at] = 0;
    if (create && !directory(path)) {
        free(path);
        return NULL;
    }
    int offset = 2;
    while (used - offset > 64) {
        path[at++] = '/';
        memcpy(path + at, encoded + offset, 64);
        at += 64;
        offset += 64;
        path[at] = 0;
        if (create && !directory(path)) {
            free(path);
            return NULL;
        }
    }
    path[at++] = '/';
    if (offset == used)
        path[at++] = '_';
    else {
        memcpy(path + at, encoded + offset, (size_t)(used - offset));
        at += (size_t)(used - offset);
    }
    strcpy(path + at, ".json");
    return path;
}
bool evidence_open(Research *r, char *error, size_t cap) {
    Systematic *b = r->systematic;
    b->evidence_dir = gl_alloc(strlen(r->state_path) + 12);
    snprintf(b->evidence_dir, strlen(r->state_path) + 12, "%s.evidence", r->state_path);
    if (!directory(b->evidence_dir)) {
        snprintf(error, cap, "cannot create evidence directory");
        return false;
    }
    char *path = gl_alloc(strlen(b->evidence_dir) + 20);
    snprintf(path, strlen(b->evidence_dir) + 20, "%s/context.json", b->evidence_dir);
    bool ok = false;
    struct stat st;
    if (!stat(path, &st)) {
        struct json_object *o = read_exact(path, r->state_limit);
        ok = o && !strcmp(str(o, "format"), "GALANTIC_EVIDENCE_1") &&
             !strcmp(str(o, "context"), r->context);
        if (o)
            json_object_put(o);
        if (!ok)
            snprintf(error, cap, "evidence context mismatch or corrupt manifest");
    } else if (errno == ENOENT) {
        struct json_object *o = json_object_new_object();
        gl_json_s(o, "format", "GALANTIC_EVIDENCE_1");
        gl_json_s(o, "context", r->context);
        size_t n = 0;
        ok = atomic_json(path, o, r->state_limit, &n, error, cap);
        json_object_put(o);
    } else
        snprintf(error, cap, "cannot inspect evidence manifest");
    free(path);
    return ok;
}
int evidence_lookup(const Research *r, const char *seq, ResearchCandidate *c, char *error, size_t cap) {
    char *path = evidence_path(r, seq, false);
    struct stat st;
    if (!path) {
        snprintf(error, cap, "invalid evidence path");
        return -1;
    }
    if (stat(path, &st)) {
        int e = errno;
        free(path);
        if (e == ENOENT)
            return 0;
        snprintf(error, cap, "cannot read physical evidence");
        return -1;
    }
    struct json_object *o = read_exact(path, r->state_limit);
    free(path);
    if (!o)
        goto bad;
    struct json_object *p = get(o, "payload"), *v = get(p, "candidate");
    if (!p || !v)
        goto invalid;
    const char *raw = json_object_to_json_string_ext(p, JSON_C_TO_STRING_PLAIN);
    char checksum[17];
    research_hex(research_hash(raw, strlen(raw)), checksum);
    if (strcmp(str(o, "format"), "GALANTIC_PHYSICAL_1") || strcmp(checksum, str(o, "checksum")) ||
        strcmp(str(p, "context"), r->context) || strcmp(str(v, "sequence"), seq) ||
        strlen(str(v, "predicted_structure")) != (size_t)r->s->n)
        goto invalid;
    *c = (ResearchCandidate){.strategy = RS_CSP,
                             .evaluation_strategy = RS_CSP,
                             .status = 1,
                             .engines = (unsigned)json_object_get_int(get(v, "engines"))};
    strcpy(c->seq, seq);
    c->hash = research_hash(seq, strlen(seq));
    Fold f = {.ok = true, .energy = json_object_get_double(get(v, "energy_kcal_mol"))};
    strcpy(f.structure, str(v, "predicted_structure"));
    if (!research_diagnose(r->s, c, &f) || c->tp != json_object_get_int(get(v, "tp")) ||
        c->fp != json_object_get_int(get(v, "fp")) || c->fn != json_object_get_int(get(v, "fn")))
        goto invalid;
    research_measure(r->p, r->s, c);
    c->target_energy_known = json_object_get_boolean(get(v, "target_energy_known")) &&
                             !strcmp(str(v, "target_energy_context"), r->systematic->energy_context);
    snprintf(c->target_energy_context, sizeof(c->target_energy_context), "%s",
             str(v, "target_energy_context"));
    c->target_energy = json_object_get_double(get(v, "target_energy_kcal_mol"));
    c->competitor_energy = json_object_get_double(get(v, "competitor_rnaeval_kcal_mol"));
    c->energy_gap = json_object_get_double(get(v, "target_minus_competitor_kcal_mol"));
    json_object_put(o);
    return 1;
invalid:
    json_object_put(o);
bad:
    snprintf(error, cap, "corrupt physical evidence; leaf remains unresolved");
    return -1;
}
bool evidence_store(Research *r, const ResearchCandidate *c, char *error, size_t cap) {
    Systematic *b = r->systematic;
    char *path = evidence_path(r, c->seq, true);
    if (!path) {
        snprintf(error, cap, "cannot create sequence-addressed evidence path");
        return false;
    }
    struct json_object *p = json_object_new_object(), *o = json_object_new_object();
    gl_json_s(p, "context", r->context);
    json_object_object_add(p, "candidate", research_candidate_json(r, c));
    const char *raw = json_object_to_json_string_ext(p, JSON_C_TO_STRING_PLAIN);
    char checksum[17];
    research_hex(research_hash(raw, strlen(raw)), checksum);
    gl_json_s(o, "format", "GALANTIC_PHYSICAL_1");
    gl_json_s(o, "checksum", checksum);
    json_object_object_add(o, "payload", p);
    size_t size = strlen(json_object_to_json_string_ext(o, JSON_C_TO_STRING_PLAIN));
    bool ok = false;
    if (size > b->disk_budget - b->disk_written) {
        snprintf(error, cap, "evidence byte budget exhausted");
        goto done;
    }
    size_t written = 0;
    ok = atomic_json(path, o, r->state_limit, &written, error, cap);
    if (ok) {
        b->disk_written += written;
        b->evidence_writes++;
    }
done:
    free(path);
    json_object_put(o);
    return ok;
}
static bool improves(const ResearchCandidate *a, const ResearchCandidate *b) {
    return a->f1 > b->f1 ||
           (a->f1 == b->f1 && (a->complete_stems > b->complete_stems ||
                               (a->complete_stems == b->complete_stems && a->fp < b->fp)));
}
/* Components are used as value-order hints, never as accepted transplants.
 * Mixing specialists may violate quotas or create distant contacts; the CSP
 * still enumerates every original option and the WHOLE RNA is folded. */
static void structural_hint(const Research *r, ResearchCandidate *hint) {
    const ResearchCandidate *best = research_best(r);
    memset(hint, 0, sizeof(*hint));
    if (best)
        *hint = *best;
    for (int id = 1; id < r->s->count; id++) {
        const Component *n = &r->s->nodes[id];
        int score = 0, donor = -1;
        for (int i = 0; i < r->count; i++)
            if (r->candidates[i].status == 1) {
                const ResearchCandidate *c = &r->candidates[i];
                int value = n->type == STEM ? c->stem_correct[id]
                                            : !!(c->component_ok[id / 64] & (UINT64_C(1) << (id % 64)));
                if (value > score) {
                    score = value;
                    donor = i;
                }
            }
        if (donor >= 0)
            for (int k = 0; k < n->count; k++)
                hint->seq[n->positions[k]] = r->candidates[donor].seq[n->positions[k]];
    }
}
int systematic_step(Research *r, char *error, size_t cap) {
    Systematic *b = r->systematic;
    ResearchCandidate hint;
    structural_hint(r, &hint);
    int next = systematic_next(b, r->p, r->s, &hint);
    if (next < 0)
        return 2;
    if (!next) {
        snprintf(error, cap, "systematic node budget or signal");
        return 0;
    }
    ResearchCandidate c = {.strategy = RS_CSP, .evaluation_strategy = RS_CSP, .status = 1, .engines = 2};
    strcpy(c.seq, b->seq);
    c.hash = research_hash(c.seq, strlen(c.seq));
    int index = -1;
    bool cached = false;
    for (int i = 0; i < r->count; i++)
        if (!strcmp(r->candidates[i].seq, c.seq)) {
            index = i;
            if (r->candidates[i].status == 1) {
                c = r->candidates[i];
                cached = true;
            }
            break;
        }
    if (!cached) {
        int hit = evidence_lookup(r, b->seq, &c, error, cap);
        if (hit < 0)
            return -1;
        cached = hit > 0;
    }
    Fold fold = {0};
    if (cached) {
        b->cache_hits++;
        fold.ok = true;
        fold.energy = c.energy;
        strcpy(fold.structure, c.predicted);
    } else {
        if (b->run_folds >= b->fold_budget) {
            snprintf(error, cap, "RNAfold budget exhausted; admissible leaf pending");
            return 0;
        }
        uint64_t reserve = 8192u + (uint64_t)r->s->n * 160u + (uint64_t)r->s->count * 200u +
                           (uint64_t)r->p->constraint_count * 320u;
        if (b->disk_budget - b->disk_written < reserve) {
            snprintf(error, cap, "evidence byte budget exhausted before physical call");
            return 0;
        }
        r->folds++;
        b->run_folds++;
        b->folds++;
        b->run_systematic_folds++;
        if (!research_checkpoint(r, error, cap))
            return -1;
        double fold_started = gl_now();
        fold = thermodynamics_fold(b->seq, false, NULL, r->timeout);
        b->fold_cpu_ms += gl_now() - fold_started;
        struct rusage usage;
        getrusage(RUSAGE_SELF, &usage);
        uint64_t rss = (uint64_t)usage.ru_maxrss * 1024u;
        if (rss > b->peak_rss_bytes)
            b->peak_rss_bytes = rss;
        strcpy(c.seq, b->seq);
        c.hash = research_hash(c.seq, strlen(c.seq));
        c.strategy = c.evaluation_strategy = RS_CSP;
        c.engines = 2;
        c.status = 1;
        if (!research_diagnose(r->s, &c, &fold)) {
            b->failures++;
            snprintf(error, cap, "RNAfold failed; systematic leaf is unresolved, not rejected");
            return -1;
        }
        r->successful++;
        c.systematic_evaluations++;
        reverse_energy(r, &c);
    }
    if (index < 0 || r->candidates[index].status == 1)
        gl_trace_fold("systematic",c.seq,r->p,r->s,&fold);
    GL_TRACE("systematic","evaluation",
        gl_json_i(trace_record,"cached",cached);
        gl_json_d(trace_record,"f1",c.f1);
        if(c.target_energy_known)
            gl_json_d(trace_record,"target_minus_mfe_kcal_mol",c.energy_gap));
    research_measure(r->p, r->s, &c);
    c.engines |= 2;
    if (!evidence_store(r, &c, error, cap))
        return -1;
    if (!b->best_known || improves(&c, &b->best)) {
        b->best = c;
        b->best_known = true;
    }
    if (index < 0 && r->count < r->capacity) {
        index = research_admit(r, c.seq, RS_CSP, 0, 0);
        /* The systematic explorer owns this leaf; do not charge its archive
         * insertion to the CSP accelerator arm. */
        if (index >= 0) {
            r->arms[RS_CSP].proposed--;
            r->arms[RS_CSP].accepted--;
        }
    }
    if (index >= 0) {
        ResearchCandidate *dest = &r->candidates[index];
        dest->engines |= 2;
        if (dest->status != 1) {
            dest->systematic_evaluations++;
            research_result(r, index, &fold, true, true);
            dest->target_energy_known = c.target_energy_known;
            dest->target_energy = c.target_energy;
            dest->competitor_energy = c.competitor_energy;
            dest->energy_gap = c.energy_gap;
            strcpy(dest->target_energy_context, c.target_energy_context);
        }
    }
    systematic_commit(b, !c.fp && !c.fn);
    if (!research_checkpoint(r, error, cap))
        return -1;
    return 1;
}

#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <json-c/json.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *structure;
} Target;

typedef struct {
    char *name;
    long limit;
} MutationConstraint;

typedef struct {
    char *id;
    char *type;
    char *initial;
    char *locks;
    char *fixture_kind;
    char *folder;
    Target *targets;
    size_t target_count;
    MutationConstraint *mutation_constraints;
    size_t mutation_constraint_count;
    size_t unsupported_constraint_count;
    bool soft_constraints;
    bool unsupported_features;
} Puzzle;

static char *normalize_candidate(const char *sequence);

static void die(const char *message) {
    fprintf(stderr, "eterna-validate: %s\n", message);
    exit(2);
}

static char *dupstr(const char *value) {
    char *copy = strdup(value ? value : "");
    if (!copy) die("memoria insuficiente");
    return copy;
}

static const char *string_field(struct json_object *object, const char *key) {
    struct json_object *value = NULL;
    if (!object || !json_object_object_get_ex(object, key, &value) ||
        !json_object_is_type(value, json_type_string)) return NULL;
    return json_object_get_string(value);
}

static const char *scalar_string_field(struct json_object *object, const char *key) {
    struct json_object *value = NULL;
    if (!object || !json_object_object_get_ex(object, key, &value)) return NULL;
    enum json_type type = json_object_get_type(value);
    if (type != json_type_string && type != json_type_int) return NULL;
    return json_object_get_string(value);
}

static char *read_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "eterna-validate: nao foi possivel abrir %s: %s\n", path, strerror(errno));
        exit(2);
    }
    if (fseek(file, 0, SEEK_END) != 0) die("erro ao ler arquivo");
    long length = ftell(file);
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) die("erro ao ler arquivo");
    char *contents = calloc((size_t)length + 1, 1);
    if (!contents) die("memoria insuficiente");
    if (fread(contents, 1, (size_t)length, file) != (size_t)length) die("leitura incompleta");
    fclose(file);
    return contents;
}

static struct json_object *parse_json_text(const char *text, const char *what) {
    enum json_tokener_error error;
    struct json_tokener *tokener = json_tokener_new();
    if (!tokener) die("memoria insuficiente");
    struct json_object *value = json_tokener_parse_ex(tokener, text, (int)strlen(text));
    error = json_tokener_get_error(tokener);
    if (error != json_tokener_success || !value) {
        fprintf(stderr, "eterna-validate: JSON invalido em %s: %s\n", what,
                json_tokener_error_desc(error));
        json_tokener_free(tokener);
        exit(2);
    }
    json_tokener_free(tokener);
    return value;
}

static char *trim(char *text) {
    while (isspace((unsigned char)*text)) text++;
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) *--end = '\0';
    return text;
}

static void add_target(Puzzle *puzzle, const char *structure) {
    puzzle->targets = realloc(puzzle->targets, (puzzle->target_count + 1) * sizeof(*puzzle->targets));
    if (!puzzle->targets) die("memoria insuficiente");
    puzzle->targets[puzzle->target_count++].structure = dupstr(structure);
}

static void parse_targets(Puzzle *puzzle, struct json_object *raw) {
    struct json_object *objective = NULL;
    const char *objective_text = string_field(raw, "objective");
    if (objective_text && *objective_text) {
        objective = parse_json_text(objective_text, "puzzle.objective");
    } else if (json_object_object_get_ex(raw, "objective", &objective) &&
               json_object_is_type(objective, json_type_string)) {
        objective = NULL;
    }

    if (objective) {
        if (!json_object_is_type(objective, json_type_array)) {
            json_object_put(objective);
            die("puzzle.objective precisa ser uma string JSON contendo array");
        }
        size_t count = json_object_array_length(objective);
        for (size_t i = 0; i < count; i++) {
            struct json_object *entry = json_object_array_get_idx(objective, i);
            const char *structure = string_field(entry, "secstruct");
            if (!structure) {
                json_object_put(objective);
                die("cada estado em objective precisa conter secstruct");
            }
            if (json_object_is_type(entry, json_type_object)) {
                json_object_object_foreach(entry, key, value) {
                    (void)value;
                    if (strcmp(key, "secstruct") != 0) puzzle->unsupported_features = true;
                }
            }
            add_target(puzzle, structure);
        }
        json_object_put(objective);
    }
    if (puzzle->target_count == 0) {
        const char *structure = string_field(raw, "secstruct");
        if (!structure || !*structure) die("puzzle sem secstruct ou objective");
        add_target(puzzle, structure);
    }
}

static void add_mutation_constraint(Puzzle *puzzle, const char *name, long limit) {
    puzzle->mutation_constraints = realloc(puzzle->mutation_constraints,
        (puzzle->mutation_constraint_count + 1) * sizeof(*puzzle->mutation_constraints));
    if (!puzzle->mutation_constraints) die("memoria insuficiente");
    MutationConstraint *constraint = &puzzle->mutation_constraints[puzzle->mutation_constraint_count++];
    constraint->name = dupstr(name);
    constraint->limit = limit;
}

static void parse_constraints(Puzzle *puzzle, const char *raw_constraints) {
    if (!raw_constraints || !*raw_constraints) return;
    char *copy = dupstr(raw_constraints);
    char **parts = NULL;
    size_t count = 0;
    char *save = NULL;
    for (char *part = strtok_r(copy, ",", &save); part; part = strtok_r(NULL, ",", &save)) {
        parts = realloc(parts, (count + 1) * sizeof(*parts));
        if (!parts) die("memoria insuficiente");
        parts[count++] = trim(part);
    }
    if (count && strcmp(parts[count - 1], "SOFT") == 0) {
        puzzle->soft_constraints = true;
        count--;
    }
    if (count % 2 != 0) {
        puzzle->unsupported_features = true;
        puzzle->unsupported_constraint_count++;
    }
    for (size_t i = 0; i + 1 < count; i += 2) {
        const char *name = parts[i];
        char *end = NULL;
        errno = 0;
        long limit = strtol(parts[i + 1], &end, 10);
        bool numeric = errno == 0 && end != parts[i + 1] && *trim(end) == '\0' && limit >= 0;
        if ((strcmp(name, "MUTATION") == 0 || strcmp(name, "MINMUTATION") == 0) && numeric) {
            add_mutation_constraint(puzzle, name, limit);
        } else {
            puzzle->unsupported_features = true;
            puzzle->unsupported_constraint_count++;
        }
    }
    free(parts);
    free(copy);
}

static Puzzle parse_puzzle(struct json_object *root) {
    Puzzle puzzle = {0};
    struct json_object *raw = root;
    struct json_object *data = NULL;
    struct json_object *nested = NULL;
    if (json_object_object_get_ex(root, "data", &data) &&
        json_object_is_type(data, json_type_object) &&
        json_object_object_get_ex(data, "puzzle", &nested) &&
        json_object_is_type(nested, json_type_object)) raw = nested;

    puzzle.id = dupstr(scalar_string_field(raw, "id") ? scalar_string_field(raw, "id") : "");
    puzzle.type = dupstr(string_field(raw, "type") ? string_field(raw, "type") : "");
    if (strcmp(puzzle.type, "Basic") != 0 && strcmp(puzzle.type, "Challenge") != 0)
        die("subconjunto suportado: puzzles type Basic ou Challenge");

    const char *fixture = string_field(root, "_fixture_kind");
    if (!fixture) fixture = string_field(raw, "_fixture_kind");
    puzzle.fixture_kind = dupstr(fixture ? fixture : "not-labeled");

    parse_targets(&puzzle, raw);
    const char *begin = string_field(raw, "beginseq");
    size_t length = strlen(puzzle.targets[0].structure);
    if (begin && *begin) {
        if (strlen(begin) != length) die("beginseq nao tem o mesmo comprimento de secstruct");
        puzzle.initial = normalize_candidate(begin);
    } else {
        puzzle.initial = malloc(length + 1);
        if (!puzzle.initial) die("memoria insuficiente");
        memset(puzzle.initial, 'A', length);
        puzzle.initial[length] = '\0';
    }

    const char *locks = string_field(raw, "locks");
    if (locks && *locks) {
        if (strlen(locks) != length) die("locks nao tem o mesmo comprimento de secstruct");
        puzzle.locks = dupstr(locks);
    } else {
        puzzle.locks = calloc(length + 1, 1);
        if (!puzzle.locks) die("memoria insuficiente");
        memset(puzzle.locks, 'o', length);
    }

    const char *tails = string_field(raw, "usetails");
    if (tails && strtol(tails, NULL, 10) > 0) puzzle.unsupported_features = true;
    struct json_object *tail_value = NULL;
    if (json_object_object_get_ex(raw, "usetails", &tail_value) &&
        json_object_is_type(tail_value, json_type_int) && json_object_get_int(tail_value) > 0)
        puzzle.unsupported_features = true;
    struct json_object *barcode = NULL;
    if (json_object_object_get_ex(raw, "check_hairpin", &barcode) &&
        json_object_get_int64(barcode) != 0) puzzle.unsupported_features = true;

    puzzle.folder = dupstr(string_field(raw, "folder") ? string_field(raw, "folder") : "unspecified");
    struct json_object *objective_value = NULL;
    if (json_object_object_get_ex(raw, "objective", &objective_value) &&
        json_object_is_type(objective_value, json_type_string) &&
        strstr(json_object_get_string(objective_value), "shift_limit"))
        puzzle.unsupported_features = true;

    struct json_object *script = NULL;
    if ((json_object_object_get_ex(raw, "rscript", &script) &&
         json_object_get_type(script) != json_type_null &&
         (!json_object_is_type(script, json_type_string) || *json_object_get_string(script))) ||
        (json_object_object_get_ex(raw, "events", &script) &&
         json_object_get_type(script) != json_type_null &&
         (!json_object_is_type(script, json_type_string) || *json_object_get_string(script))))
        puzzle.unsupported_features = true;

    parse_constraints(&puzzle, string_field(raw, "constraints"));
    return puzzle;
}

static bool valid_base(char base) {
    return base == 'A' || base == 'U' || base == 'G' || base == 'C';
}

static bool valid_structure(const char *structure, size_t expected_length) {
    size_t length = strlen(structure);
    if (length != expected_length) return false;
    long depth = 0;
    for (size_t i = 0; i < length; i++) {
        if (structure[i] == '(') depth++;
        else if (structure[i] == ')') {
            if (--depth < 0) return false;
        } else if (structure[i] != '.') return false;
    }
    return depth == 0;
}

static char *normalize_candidate(const char *sequence) {
    char *copy = dupstr(sequence);
    for (size_t i = 0; copy[i]; i++) copy[i] = (char)toupper((unsigned char)copy[i]);
    return copy;
}

static bool candidate_valid_bases(const char *candidate) {
    for (size_t i = 0; candidate[i]; i++) if (!valid_base(candidate[i])) return false;
    return true;
}

static size_t mutation_count(const char *a, const char *b, size_t length) {
    size_t mutations = 0;
    for (size_t i = 0; i < length; i++) if (a[i] != b[i]) mutations++;
    return mutations;
}

static const char *pass_fail(bool value) { return value ? "PASS" : "FAIL"; }

static void add_string(struct json_object *object, const char *key, const char *value) {
    json_object_object_add(object, key, json_object_new_string(value));
}

static void add_bool(struct json_object *object, const char *key, bool value) {
    json_object_object_add(object, key, json_object_new_boolean(value));
}

static void add_int64(struct json_object *object, const char *key, int64_t value) {
    json_object_object_add(object, key, json_object_new_int64(value));
}

static struct json_object *make_report(const Puzzle *puzzle, const char *candidate,
                                       struct json_object *reference) {
    struct json_object *report = json_object_new_object();
    size_t length = strlen(puzzle->initial);
    bool alphabet_ok = candidate_valid_bases(candidate);
    bool baseline_alphabet_ok = candidate_valid_bases(puzzle->initial);
    bool length_ok = strlen(candidate) == length;
    bool locks_ok = length_ok;
    bool structures_ok = true;
    bool mutation_constraints_ok = true;
    size_t mutations = length_ok ? mutation_count(puzzle->initial, candidate, length) : 0;
    for (size_t i = 0; i < length && locks_ok; i++) {
        if (puzzle->locks[i] == 'x' && candidate[i] != puzzle->initial[i]) locks_ok = false;
    }
    for (size_t i = 0; i < puzzle->target_count; i++) {
        if (!valid_structure(puzzle->targets[i].structure, length)) structures_ok = false;
    }
    for (size_t i = 0; i < puzzle->mutation_constraint_count; i++) {
        MutationConstraint *constraint = &puzzle->mutation_constraints[i];
        if (strcmp(constraint->name, "MUTATION") == 0 && mutations > (size_t)constraint->limit)
            mutation_constraints_ok = false;
        if (strcmp(constraint->name, "MINMUTATION") == 0 && mutations < (size_t)constraint->limit)
            mutation_constraints_ok = false;
    }
    bool input_fail = !alphabet_ok || !baseline_alphabet_ok || !length_ok || !locks_ok || !structures_ok;
    const char *overall_result = input_fail ? "FAIL_INPUT_CHECK" :
        !mutation_constraints_ok ?
            (puzzle->soft_constraints ? "CONSTRAINT_WARNING_SOFT_MAY_ALLOW_CONFIRMED_SUBMISSION" :
                                       "FAIL_CONSTRAINT_CHECK") :
        puzzle->unsupported_features ? "INDETERMINATE_UNSUPPORTED_FEATURES" :
        "INDETERMINATE_FOLDING_UNCHECKED";

    add_string(report, "format", "eterna-local-validation-v1");
    add_string(report, "fixture_kind", puzzle->fixture_kind);
    add_string(report, "puzzle_id", puzzle->id);
    add_string(report, "puzzle_type", puzzle->type);
    add_string(report, "folder", puzzle->folder);
    add_string(report, "candidate", candidate);
    add_int64(report, "sequence_length", (int64_t)strlen(candidate));
    add_int64(report, "expected_length", (int64_t)length);
    add_string(report, "sequence_alphabet", pass_fail(alphabet_ok));
    add_string(report, "beginseq_alphabet", pass_fail(baseline_alphabet_ok));
    add_string(report, "length_check", pass_fail(length_ok));
    add_string(report, "locks_check", pass_fail(locks_ok));
    add_int64(report, "target_count", (int64_t)puzzle->target_count);
    add_string(report, "dot_bracket_check", pass_fail(structures_ok));
    add_string(report, "input_prerequisites", input_fail ? "FAIL" : "PASS");
    add_int64(report, "mutation_count_from_beginseq", (int64_t)mutations);
    add_string(report, "mutation_constraints",
        puzzle->mutation_constraint_count ? pass_fail(mutation_constraints_ok) : "NOT_PRESENT");
    add_int64(report, "unsupported_constraint_count", (int64_t)puzzle->unsupported_constraint_count);
    add_bool(report, "soft_constraints_present", puzzle->soft_constraints);
    add_string(report, "feature_coverage", puzzle->unsupported_features ? "PARTIAL" : "SUPPORTED_SUBSET_ONLY");
    add_string(report, "folding_evaluation", "NOT_EVALUATED_REQUIRES_MATCHING_ETERNA_FOLDER");
    add_string(report, "overall_local_result", overall_result);
    add_string(report, "eterna_equivalence", "NOT_ESTABLISHED_NO_REAL_PUZZLE_FIXTURE");

    struct json_object *parity = json_object_new_object();
    if (!reference) {
        add_string(parity, "status", "NOT_RUN_NO_REFERENCE");
    } else {
        const char *reference_kind = string_field(reference, "_reference_kind");
        add_string(parity, "reference_kind", reference_kind ? reference_kind : "not-labeled");
        struct json_object *evaluation = NULL;
        if (!json_object_object_get_ex(reference, "displayed_evaluation", &evaluation) ||
            !json_object_is_type(evaluation, json_type_object)) {
            add_string(parity, "status", "INVALID_REFERENCE_SCHEMA");
        } else {
            struct json_object *displayed_count = NULL;
            if (!json_object_object_get_ex(evaluation, "mutation_count", &displayed_count) ||
                !json_object_is_type(displayed_count, json_type_int)) {
                add_string(parity, "status", "INCOMPLETE_REFERENCE");
            } else {
                bool same = (size_t)json_object_get_int64(displayed_count) == mutations;
                const char *reference_candidate = string_field(reference, "candidate");
                const char *reference_puzzle_id = scalar_string_field(reference, "puzzle_id");
                bool candidate_matches = !reference_candidate || strcmp(reference_candidate, candidate) == 0;
                bool puzzle_matches = !reference_puzzle_id || strcmp(reference_puzzle_id, puzzle->id) == 0;
                struct json_object *displayed_constraints = NULL;
                bool has_constraints = json_object_object_get_ex(evaluation, "mutation_constraints_satisfied", &displayed_constraints) &&
                    json_object_is_type(displayed_constraints, json_type_boolean);
                bool constraint_same = !has_constraints || json_object_get_boolean(displayed_constraints) == mutation_constraints_ok;
                bool manual_identity_missing = reference_kind &&
                    strcmp(reference_kind, "MANUAL_ETERNA_DISPLAY") == 0 &&
                    (!reference_candidate || !reference_puzzle_id);
                bool constraint_observation_missing = puzzle->mutation_constraint_count > 0 && !has_constraints;
                const char *status = manual_identity_missing || constraint_observation_missing ? "INCOMPLETE_REFERENCE" :
                    !candidate_matches || !puzzle_matches ? "FAIL_REFERENCE_IDENTITY" :
                    same && constraint_same ?
                    (reference_kind && strcmp(reference_kind, "MANUAL_ETERNA_DISPLAY") == 0 ?
                        "PASS_SUPPORTED_FIELDS_ONLY" : "PASS_HARNESS_ONLY") :
                    "FAIL_SUPPORTED_FIELDS";
                add_string(parity, "status", status);
                add_bool(parity, "candidate_matches", candidate_matches);
                add_bool(parity, "puzzle_id_matches", puzzle_matches);
                add_bool(parity, "mutation_count_matches", same);
                add_bool(parity, "mutation_constraint_status_matches", constraint_same);
                add_string(parity, "scope", "Mutation counter/constraints only; folding score and success are not compared");
            }
        }
    }
    json_object_object_add(report, "eterna_display_parity", parity);
    add_string(report, "server_submission", "DISABLED_NOT_IMPLEMENTED");
    return report;
}

static void print_usage(FILE *out) {
    fprintf(out, "Uso: eterna-validate PUZZLE.json SEQUENCIA [--reference DISPLAY.json]\n");
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        print_usage(stdout);
        return 0;
    }
    if (argc != 3 && argc != 5) {
        print_usage(stderr);
        return 2;
    }
    const char *reference_path = NULL;
    if (argc == 5) {
        if (strcmp(argv[3], "--reference") != 0) {
            print_usage(stderr);
            return 2;
        }
        reference_path = argv[4];
    }

    char *puzzle_text = read_file(argv[1]);
    struct json_object *root = parse_json_text(puzzle_text, argv[1]);
    Puzzle puzzle = parse_puzzle(root);
    char *candidate = normalize_candidate(argv[2]);
    struct json_object *reference = NULL;
    char *reference_text = NULL;
    if (reference_path) {
        reference_text = read_file(reference_path);
        reference = parse_json_text(reference_text, reference_path);
    }
    struct json_object *report = make_report(&puzzle, candidate, reference);
    puts(json_object_to_json_string_ext(report, JSON_C_TO_STRING_PRETTY));

    json_object_put(report);
    if (reference) json_object_put(reference);
    json_object_put(root);
    free(reference_text);
    free(candidate);
    free(puzzle_text);
    for (size_t i = 0; i < puzzle.target_count; i++) free(puzzle.targets[i].structure);
    for (size_t i = 0; i < puzzle.mutation_constraint_count; i++) free(puzzle.mutation_constraints[i].name);
    free(puzzle.targets);
    free(puzzle.mutation_constraints);
    free(puzzle.id);
    free(puzzle.type);
    free(puzzle.initial);
    free(puzzle.locks);
    free(puzzle.fixture_kind);
    free(puzzle.folder);
    return 0;
}

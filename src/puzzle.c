#include "galantic.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>

static struct json_object *field(struct json_object *o,const char *key) {
    struct json_object *v=NULL;
    if(o && json_object_is_type(o,json_type_object)) json_object_object_get_ex(o,key,&v);
    return v;
}
static const char *str(struct json_object *o,const char *k) {
    struct json_object *v=field(o,k); return v && json_object_is_type(v,json_type_string)?json_object_get_string(v):NULL;
}
static bool active(struct json_object *v) {
    if(!v) return false;
    if(json_object_is_type(v,json_type_string)) return *json_object_get_string(v)!=0;
    return json_object_get_type(v)!=json_type_null && (!json_object_is_type(v,json_type_int) || json_object_get_int64(v)!=0);
}
static void unknown(Puzzle *p,const char *s) { json_object_array_add(p->unsupported,json_object_new_string(s)); }
static bool rscript_ui_only(const char *script) {
    static const char *const commands[]={
        "HideArrow","HideHighlight","HideTextBox","HideTextbox","HideUI","HideUIArrow",
        "NativeMode","RNAChangeMode","RNAEnableModification","ShowArrowLocation","ShowHighlight",
        "ShowTextBoxLocation","ShowTextboxLocation","ShowUI","ShowUIArrow","ShowUIHighlight",
        "WaitForClickUI","WaitForTextBox","WaitForTextbox",NULL
    };
    if(!script || !*script) return true;
    char *copy=strdup(script); if(!copy) gl_die("memoria insuficiente");
    bool ok=true; char *save=NULL;
    for(char *part=strtok_r(copy,";\n",&save);part && ok;part=strtok_r(NULL,";\n",&save)) {
        while(isspace((unsigned char)*part)) part++;
        if(!*part) continue;
        if(!strncmp(part,"#PRE-",5)) part+=5;
        else if(*part=='#') continue;
        while(isspace((unsigned char)*part)) part++;
        char name[96]; size_t n=0;
        while((isalnum((unsigned char)*part)||*part=='_') && n+1<sizeof(name)) name[n++]=*part++;
        name[n]=0;
        if(!n || (*part && !isspace((unsigned char)*part))) { ok=false; break; }
        bool found=false; for(int i=0;commands[i];i++) if(!strcmp(name,commands[i])) found=true;
        if(!found) ok=false;
    }
    free(copy); return ok;
}
static bool number(const char *s,int *out) {
    char *end; errno=0; long v=strtol(s,&end,10);
    if(s==end) return false;
    while(isspace((unsigned char)*end)) end++;
    if(errno || *end || v<0 || v>INT_MAX/4) return false;
    *out=(int)v; return true;
}
static char *constraint_field(char **cursor) {
    char *field=*cursor;
    if(!field) return NULL;
    char *end=strchr(field,',');
    *cursor=end?end+1:NULL;
    if(end) *end=0;
    while(isspace((unsigned char)*field)) field++;
    end=field+strlen(field);
    while(end>field && isspace((unsigned char)end[-1])) *--end=0;
    return field;
}
static bool add(Puzzle *p,const char *name,int value,bool numeric) {
    if(p->constraint_count==GL_CONSTRAINTS) return false;
    Constraint *c=&p->constraints[p->constraint_count++];
    snprintf(c->name,sizeof(c->name),"%s",name); c->limit=value; c->base=c->pair_type=-1; c->kind=CT_UNKNOWN;
    if(!numeric) { unknown(p,name); return true; }
    if(strlen(name)==1 && gl_base(*name)>=0) {
        c->kind=CT_MIN; c->base=gl_base(*name);
        if(value>p->min[c->base]) p->min[c->base]=value;
    } else if(strlen(name)==4 && !strncmp(name,"MAX",3) && gl_base(name[3])>=0) {
        c->kind=CT_MAX; c->base=gl_base(name[3]);
        if(value<p->max[c->base]) p->max[c->base]=value;
    } else if(!strcmp(name,"MUTATION")) {
        c->kind=CT_MUT_MAX; if(value<p->mut_max) p->mut_max=value;
    } else if(!strcmp(name,"MINMUTATION")) {
        c->kind=CT_MUT_MIN; if(value>p->mut_min) p->mut_min=value;
    } else if(strlen(name)==13 && !strncmp(name,"CONSECUTIVE_",12) && gl_base(name[12])>=0) {
        c->kind=CT_CONSECUTIVE; c->base=gl_base(name[12]);
        if(value<p->consecutive_limit[c->base]) p->consecutive_limit[c->base]=value;
    } else if(!strcmp(name,"SHAPE") && value==0 && !strcmp(p->objective_type,"single") &&
              json_object_array_length(p->unsupported)==0) {
        /* Eterna's serialized SHAPE,0 checks the folded pair map against
         * target state 0. Its semantics are physical and are reported after
         * RNAfold; it is not experimental SHAPE reactivity data. */
        c->kind=CT_SHAPE;
    } else {
        /* Native Eterna names are asymmetric: GC is a maximum, AU/GU minima. */
        const char *names[]={"AU","GU","GC","AUMAX","GUMAX","GCMIN"};
        for(int k=0;k<6;k++) if(!strcmp(name,names[k])) {
            c->pair_type=k%3;
            c->kind=(k==0 || k==1 || k==5)?CT_PAIR_MIN:CT_PAIR_MAX;
            p->pair_constraints=true;
            if(c->kind==CT_PAIR_MIN) { if(value>p->pair_min[c->pair_type]) p->pair_min[c->pair_type]=value; }
            else if(value<p->pair_max[c->pair_type]) p->pair_max[c->pair_type]=value;
            break;
        }
    }
    if(c->kind==CT_UNKNOWN) unknown(p,name);
    return true;
}
bool puzzle_load(Puzzle *p,const char *path,char *error,size_t cap) {
    memset(p,0,sizeof(*p)); p->unsupported=json_object_new_array();
    struct json_object *root=json_object_from_file(path), *objective=NULL;
    bool owned=false,ok=false;
    if(!root || !json_object_is_type(root,json_type_object)) { snprintf(error,cap,"JSON de puzzle invalido"); goto done; }
    struct json_object *raw=root,*data=field(root,"data");
    if(data && field(data,"puzzle")) raw=field(data,"puzzle");
    if(!json_object_is_type(raw,json_type_object)) goto malformed;
    const char *target=str(raw,"secstruct");
    objective=field(raw,"objective");
    if(active(objective)) {
        if(json_object_is_type(objective,json_type_string)) { objective=json_tokener_parse(json_object_get_string(objective)); owned=true; }
        if(!objective || !json_object_is_type(objective,json_type_array) || !json_object_array_length(objective)) goto malformed;
        if(json_object_array_length(objective)!=1) unknown(p,"multiple_objectives");
        struct json_object *first=json_object_array_get_idx(objective,0); target=str(first,"secstruct");
        if(!first || !json_object_is_type(first,json_type_object)) goto malformed;
        const char *objective_type=str(first,"type");
        snprintf(p->objective_type,sizeof(p->objective_type),"%s",objective_type?objective_type:"");
        json_object_object_foreach(first,key,v) {
            (void)v;
            if(!strcmp(key,"secstruct")) continue;
            /* "single" is the one-objective secondary-structure mode consumed
             * above. Other objective types still require explicit support. */
            if(!strcmp(key,"type") && objective_type && !strcmp(objective_type,"single")) continue;
            /* These fields affect editor alignment/numbering or display. They
             * do not change the target base-pair map evaluated by this solver. */
            if(!strcmp(key,"shift_limit")) {
                if(!json_object_is_type(v,json_type_int) || json_object_get_int(v)<0) unknown(p,"shift_limit");
                else p->shift_limit=json_object_get_int(v);
                continue;
            }
            if(!strcmp(key,"shift_locks")) {
                if(!json_object_is_type(v,json_type_string) || *json_object_get_string(v)) unknown(p,"shift_locks");
                else snprintf(p->shift_locks,sizeof(p->shift_locks),"%s",json_object_get_string(v));
                continue;
            }
            if(!strcmp(key,"custom-numbering") || !strcmp(key,"annotations")) continue;
            if(!strcmp(key,"structure_constrained_bases")) {
                if(!json_object_is_type(v,json_type_array) || json_object_array_length(v)!=0)
                    unknown(p,"structure_constrained_bases");
                continue;
            }
            unknown(p,key);
        }
    }
    if(!target || !*target) goto malformed;
    if(strlen(target)>GL_MAX) {
        snprintf(error,cap,"estrutura excede o limite local (%zu bases, limite %d)",strlen(target),GL_MAX);
        GL_TRACE("puzzle", "length_limit",
            gl_json_i(trace_record,"target_length",(int64_t)strlen(target));
            gl_json_i(trace_record,"limit",GL_MAX));
        goto done;
    }
    p->n=(int)strlen(target); strcpy(p->target,target);
    struct json_object *id=field(raw,"id"); snprintf(p->id,sizeof(p->id),"%s",id?json_object_get_string(id):"");
    snprintf(p->folder,sizeof(p->folder),"%s",str(raw,"folder")?str(raw,"folder"):"unspecified");
    snprintf(p->puzzle_type,sizeof(p->puzzle_type),"%s",str(raw,"type")?str(raw,"type"):"");
    const char *initial=str(raw,"beginseq"),*locks=str(raw,"locks");
    if(initial && *initial && strlen(initial)!=(size_t)p->n) goto malformed;
    if(locks && *locks && strlen(locks)!=(size_t)p->n) goto malformed;
    for(int i=0;i<p->n;i++) {
        p->initial[i]=initial && *initial?(char)toupper((unsigned char)initial[i]):'A';
        if(gl_base(p->initial[i])<0) goto malformed;
        p->locks[i]=locks && *locks?locks[i]:'o';
        if(p->locks[i]!='x' && p->locks[i]!='o' && p->locks[i]!='.') goto malformed;
        p->domains[i]=p->locks[i]=='x'?(uint8_t)(1<<gl_base(p->initial[i])):15;
    }
    struct json_object *domains=field(raw,"domains");
    if(domains) {
        if(!json_object_is_type(domains,json_type_array) || json_object_array_length(domains)!=(size_t)p->n) goto malformed;
        for(int i=0;i<p->n;i++) {
            struct json_object *v=json_object_array_get_idx(domains,i); uint8_t mask=0;
            if(!json_object_is_type(v,json_type_string)) goto malformed;
            for(const char *b=json_object_get_string(v);*b;b++) { int k=gl_base(*b); if(k<0) goto malformed; mask|=1<<k; }
            p->domains[i]&=mask;
        }
    }
    for(int b=0;b<4;b++) { p->max[b]=p->n; p->consecutive_limit[b]=p->n+1; }
    int target_pairs=0; for(int i=0;i<p->n;i++) target_pairs+=p->target[i]=='(';
    for(int k=0;k<PAIR_KINDS;k++) p->pair_max[k]=target_pairs;
    p->mut_max=p->n;
    struct json_object *cs=field(raw,"constraints");
    if(cs && json_object_is_type(cs,json_type_string)) {
        char *copy=strdup(json_object_get_string(cs));
        if(!copy) gl_die("memoria insuficiente");
        char *cursor=*copy?copy:NULL, *name;
        while((name=constraint_field(&cursor))) {
            char *arg=constraint_field(&cursor);
            if(!*name) {
                unknown(p,"empty_constraint_name");
                continue;
            }
            if(!strcmp(name,"SOFT")) {
                p->soft_constraints=true;
                /* Eterna serializes the puzzle-level soft flag as SOFT,0. */
                if(arg && strcmp(arg,"0")) unknown(p,"soft_constraint_parameter");
                continue;
            }
            int v=0; bool numeric=arg && number(arg,&v);
            if(!add(p,name,v,numeric)) { free(copy); goto malformed; }
        }
        free(copy);
    } else if(cs && json_object_is_type(cs,json_type_array)) {
        for(size_t i=0;i<json_object_array_length(cs);i++) {
            struct json_object *c=json_object_array_get_idx(cs,i),*args=field(c,"args");
            const char *name=str(c,"name"); int v=0;
            bool numeric=args && json_object_is_type(args,json_type_array) && json_object_array_length(args)==1 &&
                json_object_is_type(json_object_array_get_idx(args,0),json_type_int) && number(json_object_get_string(json_object_array_get_idx(args,0)),&v);
            struct json_object *hard=field(c,"hard");
            bool soft=hard && json_object_is_type(hard,json_type_boolean) && !json_object_get_boolean(hard);
            bool invalid_hard=hard && !json_object_is_type(hard,json_type_boolean);
            if(soft) p->soft_constraints=true;
            /* Object-form soft semantics are unknown. Keep the rule visible as
             * unsupported without applying its limits to the hard CSP. */
            if(!name || !add(p,name,v,numeric && !soft && !invalid_hard)) goto malformed;
        }
    } else if(active(cs)) goto malformed;
    const char *features[]={"usetails","check_hairpin","barcode_start","barcode_length","events","oligo","anti_secstruct","experimental","boosters","temperature","salt","parameters",NULL};
    for(int i=0;features[i];i++) if(active(field(raw,features[i]))) unknown(p,features[i]);
    const char *rscript=str(raw,"rscript");
    if(active(field(raw,"rscript"))) {
        p->rscript_ui_only=rscript && rscript_ui_only(rscript);
        if(!p->rscript_ui_only) unknown(p,"rscript");
    }
    struct json_object *structure_bases=field(raw,"structure_constrained_bases");
    if(structure_bases && (!json_object_is_type(structure_bases,json_type_array) ||
                           json_object_array_length(structure_bases)!=0)) unknown(p,"structure_constrained_bases");
    if(str(raw,"rna_type") && strcmp(str(raw,"rna_type"),"single")) unknown(p,"rna_type");
    if(strcmp(p->folder,"unspecified") && strcmp(p->folder,"Vienna") && strcmp(p->folder,"Vienna2") && strcmp(p->folder,"RNAfold")) unknown(p,"requested_folder_not_implemented");
    ok=true; goto done;
malformed:
    snprintf(error,cap,"schema/comprimento/alfabeto/restricao invalido (limite %d bases)",GL_MAX);
done:
    GL_TRACE("puzzle", ok ? "loaded" : "rejected",
        gl_json_s(trace_record,"path",path);
        if(ok) {
            gl_json_s(trace_record,"id",p->id);
            gl_json_s(trace_record,"folder",p->folder);
            gl_json_i(trace_record,"length",p->n);
            json_object_object_add(trace_record,"unsupported",json_object_get(p->unsupported));
            struct json_object *rules=json_object_new_array();
            for(int k=0;k<p->constraint_count;k++) {
                struct json_object *rule=json_object_new_object();
                gl_json_s(rule,"name",p->constraints[k].name);
                gl_json_i(rule,"argument",p->constraints[k].limit);
                gl_json_i(rule,"supported",p->constraints[k].kind!=CT_UNKNOWN);
                json_object_array_add(rules,rule);
            }
            json_object_object_add(trace_record,"rules",rules);
        } else gl_json_s(trace_record,"reason",error));
    if(owned && objective) json_object_put(objective);
    if(root) json_object_put(root);
    return ok;
}

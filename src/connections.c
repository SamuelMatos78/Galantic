#include "galantic.h"

/* No ownership transfer: the stem owns the pair and its loop borrows it.
 * Indices always refer to the original target, including zero-length loops. */
int component_ports(const Structure *s,const Puzzle *p,const Construction *c,int id,
                    int group,ConnectionPort out[GL_PORTS]) {
    if(id<0 || id>=s->count || group<0 || group>GL_MAX) return 0;
    const Component *n=&s->nodes[id]; int used=0;
    for(int k=group*GL_PORTS;k<n->interface_count && used<GL_PORTS;k++) {
        Pair pair=n->interfaces[k];
        ConnectionPort v={.pair=pair,.component=id,.neighbour=-1};
        if(pair.left<0 || pair.right>=s->n || pair.left>=pair.right) { out[used++]=v; continue; }
        bool inner=false;
        if(n->type==STEM) {
            inner=k==1; v.role=inner?PORT_STEM_INNER:PORT_STEM_OUTER;
            v.neighbour=inner?n->first_child:n->parent;
        } else {
            bool closing=n->parent>=0 && s->nodes[n->parent].type==STEM && k==0;
            v.role=closing?PORT_LOOP_CLOSING:PORT_LOOP_BRANCH;
            inner=!closing; v.neighbour=s->owner[pair.left];
        }
        v.continuation[0]=pair.left+(inner?1:-1);
        v.continuation[1]=pair.right+(inner?-1:1);
        for(int z=0;z<2;z++) {
            int pos=z?pair.right:pair.left;
            v.domains[z]=p->domains[pos];
            if(c && c->seq[pos]) {
                int b=gl_base(c->seq[pos]); v.domains[z]&=b<0?0:1<<b;
            }
        }
        v.pair_mask=p->pair_domains[pair.left]?p->pair_domains[pair.left]:63;
        out[used++]=v;
    }
    return used;
}
bool ports_compatible(const Structure *s,const ConnectionPort *a,const ConnectionPort *b) {
    int l=a->pair.left,r=a->pair.right;
    if(l<0 || r>=s->n || l>=r || b->pair.left!=l || b->pair.right!=r ||
       s->partner[l]!=r || s->partner[r]!=l ||
       a->component!=b->neighbour || b->component!=a->neighbour) return false;
    bool roles=(a->role==PORT_STEM_OUTER && b->role==PORT_LOOP_BRANCH) ||
               (a->role==PORT_STEM_INNER && b->role==PORT_LOOP_CLOSING) ||
               (b->role==PORT_STEM_OUTER && a->role==PORT_LOOP_BRANCH) ||
               (b->role==PORT_STEM_INNER && a->role==PORT_LOOP_CLOSING);
    if(!roles) return false;
    int step=a->role==PORT_STEM_INNER || a->role==PORT_LOOP_BRANCH?1:-1;
    if(a->continuation[0]!=l+step || a->continuation[1]!=r-step ||
       b->continuation[0]!=l-step || b->continuation[1]!=r+step) return false;
    for(int k=0;k<6;k++) if((a->pair_mask & b->pair_mask)&(1<<k)) {
        int x=1<<gl_base(gl_pairs[k][0]),y=1<<gl_base(gl_pairs[k][1]);
        if((a->domains[0]&b->domains[0]&x) && (a->domains[1]&b->domains[1]&y)) return true;
    }
    return false;
}
bool component_connections(const Structure *s,const Puzzle *p,const Construction *c,int id,Stats *st) {
    if(id<0 || id>=s->count) return false;
    ConnectionPort a[GL_PORTS],b[GL_PORTS]; int na;
    for(int group=0;(na=component_ports(s,p,c,id,group,a));group++) for(int i=0;i<na;i++) {
        bool found=false; int nb;
        if(st) st->interface_checks++;
        for(int g=0;!found && (nb=component_ports(s,p,c,a[i].neighbour,g,b));g++)
            for(int j=0;j<nb;j++) if(ports_compatible(s,&a[i],&b[j])) { found=true; break; }
        if(!found) { if(st) st->interface_rejections++; return false; }
    }
    return true;
}

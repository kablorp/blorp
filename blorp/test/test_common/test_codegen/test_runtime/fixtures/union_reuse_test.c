/* Drives the reuse helpers emitted for union_reuse_suite.brp's SOURCE. The
   suite admits these C names only after checking the program's typed
   catalogue: union 0 is the boxed Chain, whose variant 0 is
   Link(String, Chain) and variant 1 is End. Allocator wrappers around the
   included runtime count each allocation and release; each mode prints what
   they observed. The suite runs the probe under the strict leak check, and
   ASan rejects any use of a released object. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "union_reuse_memory.c"

static size_t allocations, releases;
static void *observed_allocate(size_t bytes){allocations++;return blorp_memory_allocate(bytes);}
static void observed_release(void *address){if(address)releases++;blorp_memory_release(address);}
#undef blorp_memory_allocate
#undef blorp_memory_release
#define blorp_memory_allocate observed_allocate
#define blorp_memory_release observed_release
#include "union_reuse_values.c"
#undef blorp_memory_allocate
#undef blorp_memory_release

typedef struct blorp_u_0 chain;

static struct blorp_string *text(const char *bytes){return blorp_string_from_bytes(bytes,strlen(bytes));}

static chain *end(void){return blorp_union_make_0((chain){.tag=blorp_v_0_1});}

/* The node takes the reference to each payload it is given, as a constructor does. */
static chain *link(struct blorp_string *head,chain *rest){
    return blorp_union_make_0((chain){.tag=blorp_v_0_0,.payload.blorp_up_0={head,rest}});
}

/* The payloads a unique node's reuse releases, and whether the node comes
   back and is refilled in place: `nodes` counts the allocations of the refill
   beyond the payloads it is given. */
static void report_kept(int kept,size_t released,int in_place,size_t nodes){
    printf("kept %d released %zu filled in place %d nodes made %zu\n",kept,released,in_place,nodes);
}

static void unique(void){
    chain *value=link(text("left"),end());
    const size_t before=releases;
    chain *node=blorp_union_reuse_0(value);
    const size_t released=releases-before;
    struct blorp_string *head=text("new");
    chain *rest=end();
    const size_t made=allocations;
    chain *filled=blorp_union_make_into_0(node,(chain){.tag=blorp_v_0_0,.payload.blorp_up_0={head,rest}});
    report_kept(node==value,released,filled==node,allocations-made);
    blorp_union_drop_0(filled);
}

/* One node fits every variant: a Link's node comes back holding an End. */
static void variant(void){
    chain *value=link(text("left"),end());
    const size_t before=releases;
    chain *node=blorp_union_reuse_0(value);
    const size_t released=releases-before;
    const size_t made=allocations;
    chain *filled=blorp_union_make_into_0(node,(chain){.tag=blorp_v_0_1});
    report_kept(node==value,released,filled==node&&filled->tag==blorp_v_0_1,allocations-made);
    blorp_union_drop_0(filled);
}

/* Another owner holds the node, so the reuse is the drop of this owner. */
static void shared(void){
    chain *value=link(text("left"),end());
    blorp_union_dup_0(value);
    const size_t before=releases;
    chain *node=blorp_union_reuse_0(value);
    printf("node %s count %llu released %zu\n",node?"kept":"null",
        (unsigned long long)atomic_load(&value->references),releases-before);
    blorp_union_drop_0(value);
}

/* A constant's node sits at its base, and a read acquires it. */
static void static_node(void){
    chain *value=link(text("left"),end());
    atomic_store(&value->references,BLORP_STATIC_RECORD_REFERENCES);
    blorp_union_dup_0(value);
    const size_t before=releases;
    chain *node=blorp_union_reuse_0(value);
    printf("node %s at base %d released %zu\n",node?"kept":"null",
        atomic_load(&value->references)==BLORP_STATIC_RECORD_REFERENCES,releases-before);
    atomic_store(&value->references,UINT64_C(1));
    blorp_union_drop_0(value);
}

static void fresh(void){
    struct blorp_string *head=text("left");
    chain *rest=end();
    const size_t made=allocations;
    chain *value=blorp_union_make_into_0(NULL,(chain){.tag=blorp_v_0_0,.payload.blorp_up_0={head,rest}});
    printf("nodes made %zu count %llu\n",allocations-made,(unsigned long long)atomic_load(&value->references));
    blorp_union_drop_0(value);
}

/* Every Link holds one String, so the String is freed with the last of them.
   The reuse releases the chain under the kept node, 100,000 Links and an
   End, far past BLORP_RELEASE_DEPTH_LIMIT, then the String. */
static void deep(void){
    enum { LINKS = 100000 };
    struct blorp_string *item=text("item");
    chain *rest=end();
    for(int index=0;index<LINKS;index++){blorp_string_retain(item);rest=link(item,rest);}
    chain *value=link(item,rest);
    const size_t before=releases;
    chain *node=blorp_union_reuse_0(value);
    const size_t released=releases-before;
    const size_t made=allocations;
    chain *filled=blorp_union_make_into_0(node,(chain){.tag=blorp_v_0_1});
    report_kept(node==value,released,filled==node,allocations-made);
    blorp_union_drop_0(filled);
}

int main(int argc,char **argv){
    blorp_memory_start();
    const char *mode=argc>1?argv[1]:"";
    if(strcmp(mode,"unique")==0)unique();
    else if(strcmp(mode,"variant")==0)variant();
    else if(strcmp(mode,"shared")==0)shared();
    else if(strcmp(mode,"static")==0)static_node();
    else if(strcmp(mode,"fresh")==0)fresh();
    else if(strcmp(mode,"deep")==0)deep();
    else return 2;
    return blorp_memory_finish(0);
}

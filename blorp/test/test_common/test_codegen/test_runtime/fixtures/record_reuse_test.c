/* Drives the reuse helpers emitted for record_reuse_suite.brp's SOURCE. The
   suite admits these C names only after checking the program's typed
   catalogue: record 0 is Pair { left: String, right: String }; record 1 is
   Bag { items: List[String], extra: List[Int] }, which joins the release
   scheduler; record 2 is Choice { text: String, picked: Maybe }, holding the
   inline union Maybe (union 0, Present(String) or Absent); and record 3 is
   Marked { text: String, mark: Void, note: String }, whose Void field has no
   C member. Allocator wrappers around the included runtime count each
   allocation and release; each mode prints what they observed. The suite runs
   the probe under the strict leak check, and ASan rejects any use of a
   released object. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "reuse_memory.c"

static size_t allocations, releases;
static void *observed_allocate(size_t bytes){allocations++;return blorp_memory_allocate(bytes);}
static void observed_release(void *address){if(address)releases++;blorp_memory_release(address);}
#undef blorp_memory_allocate
#undef blorp_memory_release
#define blorp_memory_allocate observed_allocate
#define blorp_memory_release observed_release
#include "reuse_values.c"
#undef blorp_memory_allocate
#undef blorp_memory_release

static struct blorp_string *text(const char *bytes){return blorp_string_from_bytes(bytes,strlen(bytes));}

static blorp_r_0 pair(void){
    return blorp_record_make_0((struct blorp_r_0){.blorp_rf_0_0=text("left"),.blorp_rf_0_1=text("right")});
}

/* The fields a unique cell's reuse releases, and whether the cell comes back
   and is filled in place: `cells` counts the allocations of the refill beyond
   the `children` its new fields allocate. */
static void report_kept(int kept,size_t released,int in_place,size_t cells){
    printf("kept %d released %zu filled in place %d cells made %zu\n",kept,released,in_place,cells);
}

static void unique(void){
    blorp_r_0 value=pair();
    const size_t before=releases;
    blorp_r_0 cell=blorp_record_reuse_0(value);
    const size_t released=releases-before;
    struct blorp_string *left=text("new"),*right=text("other");
    const size_t made=allocations;
    blorp_r_0 filled=blorp_record_make_into_0(cell,(struct blorp_r_0){.blorp_rf_0_0=left,.blorp_rf_0_1=right});
    report_kept(cell==value,released,filled==cell,allocations-made);
    blorp_record_drop_0(filled);
}

/* Another owner holds the record, so the reuse is the drop of this owner. */
static void shared(void){
    blorp_r_0 value=pair();
    blorp_record_dup_0(value);
    const size_t before=releases;
    blorp_r_0 cell=blorp_record_reuse_0(value);
    printf("cell %s count %llu released %zu\n",cell?"kept":"null",
        (unsigned long long)atomic_load(&value->references),releases-before);
    blorp_record_drop_0(value);
}

/* A constant's cell sits at its base, and a read acquires it. */
static void static_cell(void){
    blorp_r_0 value=pair();
    atomic_store(&value->references,BLORP_STATIC_RECORD_REFERENCES);
    blorp_record_dup_0(value);
    const size_t before=releases;
    blorp_r_0 cell=blorp_record_reuse_0(value);
    printf("cell %s at base %d released %zu\n",cell?"kept":"null",
        atomic_load(&value->references)==BLORP_STATIC_RECORD_REFERENCES,releases-before);
    atomic_store(&value->references,UINT64_C(1));
    blorp_record_drop_0(value);
}

static void fresh(void){
    struct blorp_string *left=text("left"),*right=text("right");
    const size_t made=allocations;
    blorp_r_0 value=blorp_record_make_into_0(NULL,(struct blorp_r_0){.blorp_rf_0_0=left,.blorp_rf_0_1=right});
    printf("cells made %zu count %llu\n",allocations-made,(unsigned long long)atomic_load(&value->references));
    blorp_record_drop_0(value);
}

/* The items List holds one String twice: its release frees the List, then
   the String, and the extra List is freed. */
static void deep(void){
    struct blorp_string *item=text("item");
    blorp_r_1 value=blorp_record_make_1((struct blorp_r_1){
        .blorp_rf_1_0=blorp_list_repeat_0_s(item,2),.blorp_rf_1_1=blorp_list_repeat_0_i(1,2)});
    blorp_string_release(item);
    const size_t before=releases;
    blorp_r_1 cell=blorp_record_reuse_1(value);
    const size_t released=releases-before;
    struct blorp_string *again=text("again");
    struct blorp_l_0_s *items=blorp_list_repeat_0_s(again,1);
    blorp_string_release(again);
    struct blorp_l_0_i *extra=blorp_list_repeat_0_i(2,1);
    const size_t made=allocations;
    blorp_r_1 filled=blorp_record_make_into_1(cell,(struct blorp_r_1){.blorp_rf_1_0=items,.blorp_rf_1_1=extra});
    report_kept(cell==value,released,filled==cell,allocations-made);
    blorp_record_drop_1(filled);
}

static void choice(void){
    blorp_r_2 value=blorp_record_make_2((struct blorp_r_2){.blorp_rf_2_0=text("text"),
        .blorp_rf_2_1={.tag=blorp_v_0_0,.payload.blorp_up_0={.blorp_uf_0=text("picked")}}});
    const size_t before=releases;
    blorp_r_2 cell=blorp_record_reuse_2(value);
    const size_t released=releases-before;
    struct blorp_string *kept=text("kept");
    const size_t made=allocations;
    blorp_r_2 filled=blorp_record_make_into_2(cell,(struct blorp_r_2){.blorp_rf_2_0=kept,.blorp_rf_2_1={.tag=blorp_v_0_1}});
    report_kept(cell==value,released,filled==cell,allocations-made);
    blorp_record_drop_2(filled);
}

static void unit(void){
    blorp_r_3 value=blorp_record_make_3((struct blorp_r_3){.blorp_rf_3_0=text("text"),.blorp_rf_3_2=text("note")});
    const size_t before=releases;
    blorp_r_3 cell=blorp_record_reuse_3(value);
    const size_t released=releases-before;
    struct blorp_string *first=text("first"),*second=text("second");
    const size_t made=allocations;
    blorp_r_3 filled=blorp_record_make_into_3(cell,(struct blorp_r_3){.blorp_rf_3_0=first,.blorp_rf_3_2=second});
    report_kept(cell==value,released,filled==cell,allocations-made);
    blorp_record_drop_3(filled);
}

int main(int argc,char **argv){
    blorp_memory_start();
    const char *mode=argc>1?argv[1]:"";
    if(strcmp(mode,"unique")==0)unique();
    else if(strcmp(mode,"shared")==0)shared();
    else if(strcmp(mode,"static")==0)static_cell();
    else if(strcmp(mode,"fresh")==0)fresh();
    else if(strcmp(mode,"deep")==0)deep();
    else if(strcmp(mode,"union")==0)choice();
    else if(strcmp(mode,"void")==0)unit();
    else return 2;
    return blorp_memory_finish(0);
}

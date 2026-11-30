/* Drives the helpers emitted for guarded_cell_suite.brp's SOURCE. The suite
   admits these C names only after checking the program's typed catalogue:
   record 0 is the kernel cell of a List[String], whose release joins deep
   release, record 1 the cell of an Int, whose release does not, and record 2
   the cell of Void. Each mode prints how many allocations a step leaves live
   beyond those live when it began, read from the memory runtime's own counts;
   the suite runs it under the strict leak check, and ASan rejects any use of a
   released cell or value.
   The `taken` mode instead locks a cell by hand and drops it, which must stop
   the program with the kernel's invariant. */
#include "cell_memory.c"
#include "cell_records.c"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

enum {RACING_ROUNDS=1000};

static size_t live_since(size_t start){return blorp_memory_counts.live-start;}

/* A cell holding a List of one String: the String, the List and the cell. */
static blorp_r_0 names(void){
    struct blorp_string *name=blorp_string_from_bytes("one",3);
    struct blorp_l_0_s *values=blorp_list_repeat_0_s(name,1);
    blorp_string_release(name);
    return blorp_record_make_0(values);
}

/* A copy shares the cell; only the second drop releases it and its value. */
static void copy(void){
    const size_t start=blorp_memory_counts.live;
    blorp_r_0 cell=names();
    const size_t made=live_since(start);
    blorp_record_dup_0(cell);
    blorp_record_drop_0(cell);
    const size_t after_one=live_since(start);
    blorp_record_drop_0(cell);
    printf("made %zu after one drop %zu after both %zu\n",made,after_one,live_since(start));
}

static void integer(void){
    const size_t start=blorp_memory_counts.live;
    blorp_r_1 cell=blorp_record_make_1(7);
    const size_t made=live_since(start);
    blorp_record_dup_1(cell);
    blorp_record_drop_1(cell);
    const size_t after_one=live_since(start);
    blorp_record_drop_1(cell);
    printf("made %zu after one drop %zu after both %zu\n",made,after_one,live_since(start));
}

/* Void has no C value, so the cell's make takes nothing and stores no slot. */
static void unit(void){
    const size_t start=blorp_memory_counts.live;
    blorp_r_2 cell=blorp_record_make_2();
    const size_t made=live_since(start);
    blorp_record_dup_2(cell);
    blorp_record_drop_2(cell);
    const size_t after_one=live_since(start);
    blorp_record_drop_2(cell);
    printf("made %zu after one drop %zu after both %zu\n",made,after_one,live_since(start));
}

static void *drop_names(void *cell){
    blorp_record_drop_0((blorp_r_0)cell);
    return NULL;
}

/* Main drops its reference first, so the last one, and with it the cell's
   release, is dropped on the second thread. */
static void last_on_thread(void){
    const size_t start=blorp_memory_counts.live;
    blorp_r_0 cell=names();
    blorp_record_dup_0(cell);
    blorp_record_drop_0(cell);
    const size_t before=live_since(start);
    pthread_t other;
    if(pthread_create(&other,NULL,drop_names,cell)!=0)return;
    if(pthread_join(other,NULL)!=0)return;
    printf("held %zu after the thread's drop %zu\n",before,live_since(start));
}

/* Both threads drop at once, so either may release the cell. */
static void racing(void){
    const size_t start=blorp_memory_counts.live;
    size_t rounds=0;
    for(int round=0;round<RACING_ROUNDS;round++){
        blorp_r_0 cell=names();
        blorp_record_dup_0(cell);
        pthread_t other;
        if(pthread_create(&other,NULL,drop_names,cell)!=0)return;
        blorp_record_drop_0(cell);
        if(pthread_join(other,NULL)!=0)return;
        rounds++;
    }
    printf("rounds %zu live %zu\n",rounds,live_since(start));
}

/* A taken cell is locked with its slot empty, so dropping its last reference
   is a defect in the kernel. */
static void taken(void){
    blorp_r_0 cell=names();
    blorp_kernel_lock(&cell->lock);
    blorp_record_drop_0(cell);
}

int main(int argc,char **argv){
    blorp_memory_start();
    const char *mode=argc>1?argv[1]:"";
    if(strcmp(mode,"copy")==0)copy();
    else if(strcmp(mode,"integer")==0)integer();
    else if(strcmp(mode,"unit")==0)unit();
    else if(strcmp(mode,"last_on_thread")==0)last_on_thread();
    else if(strcmp(mode,"racing")==0)racing();
    else if(strcmp(mode,"taken")==0)taken();
    else return 2;
    return blorp_memory_finish(0);
}

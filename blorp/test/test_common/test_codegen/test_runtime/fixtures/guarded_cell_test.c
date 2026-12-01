/* Drives the helpers emitted for guarded_cell_suite.brp's SOURCE. The suite
   admits these C names only after checking the program's typed catalogue:
   record 0 is the kernel cell of a List[String], whose release joins deep
   release, record 1 the cell of an Int, whose release does not, and record 2
   the cell of Void. Each mode prints how many allocations a step leaves live
   beyond those live when it began, read from the memory runtime's own counts;
   the suite runs it under the strict leak check, and ASan rejects any use of a
   released cell or value. The `taken` and `untaken_put` modes instead break
   the pairing of take and put, which must stop the program with the kernel's
   invariant. */
#include "cell_memory.c"
#include "cell_records.c"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

enum {RACING_ROUNDS=1000};

static size_t live_since(size_t start){return blorp_memory_counts.live-start;}

/* A List of one String: the String and the List. */
static struct blorp_l_0_s *names_value(void){
    struct blorp_string *name=blorp_string_from_bytes("one",3);
    struct blorp_l_0_s *values=blorp_list_repeat_0_s(name,1);
    blorp_string_release(name);
    return values;
}

/* A cell holding names_value(): the String, the List and the cell. */
static blorp_r_0 names(void){return blorp_record_make_0(names_value());}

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

/* A Void value is passed as its unit byte, which the cell does not store. */
static void unit(void){
    const size_t start=blorp_memory_counts.live;
    blorp_r_2 cell=blorp_record_make_2(0);
    (void)blorp_record_put_2(cell,blorp_record_take_2(cell));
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

/* Take moves the List out with no count operation, and put moves it back. */
static void take_put(void){
    const size_t start=blorp_memory_counts.live;
    blorp_r_0 cell=names();
    const size_t made=live_since(start);
    struct blorp_l_0_s *values=blorp_record_take_0(cell);
    (void)blorp_record_put_0(cell,values);
    const size_t after=live_since(start);
    blorp_record_drop_0(cell);
    printf("made %zu taken and put %zu after the drop %zu\n",made,after,live_since(start));
}

static void *add_rounds(void *cell){
    for(int round=0;round<RACING_ROUNDS;round++){
        const int64_t value=blorp_record_take_1((blorp_r_1)cell);
        (void)blorp_record_put_1((blorp_r_1)cell,value+1);
    }
    return NULL;
}

/* Two threads each add one RACING_ROUNDS times, a take then a put under the
   cell's lock, so no addition is lost. */
static void racing_updates(void){
    blorp_r_1 cell=blorp_record_make_1(0);
    pthread_t other;
    if(pthread_create(&other,NULL,add_rounds,cell)!=0)return;
    (void)add_rounds(cell);
    if(pthread_join(other,NULL)!=0)return;
    const int64_t value=blorp_record_take_1(cell);
    (void)blorp_record_put_1(cell,value);
    blorp_record_drop_1(cell);
    printf("value %lld\n",(long long)value);
}

/* A taken cell is locked with its slot empty, so dropping its last reference
   is a defect in the kernel. */
static void taken(void){
    blorp_r_0 cell=names();
    (void)blorp_record_take_0(cell);
    blorp_record_drop_0(cell);
}

/* A put into a cell no take locked would overwrite the value it owns. */
static void untaken_put(void){
    blorp_r_0 cell=names();
    (void)blorp_record_put_0(cell,names_value());
}

int main(int argc,char **argv){
    blorp_memory_start();
    const char *mode=argc>1?argv[1]:"";
    if(strcmp(mode,"copy")==0)copy();
    else if(strcmp(mode,"integer")==0)integer();
    else if(strcmp(mode,"unit")==0)unit();
    else if(strcmp(mode,"last_on_thread")==0)last_on_thread();
    else if(strcmp(mode,"racing")==0)racing();
    else if(strcmp(mode,"take_put")==0)take_put();
    else if(strcmp(mode,"racing_updates")==0)racing_updates();
    else if(strcmp(mode,"taken")==0)taken();
    else if(strcmp(mode,"untaken_put")==0)untaken_put();
    else return 2;
    return blorp_memory_finish(0);
}

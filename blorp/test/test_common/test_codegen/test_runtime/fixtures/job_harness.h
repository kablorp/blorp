/* What a probe of a blocking job adds to carrier_harness.h, which fiber_test.c includes without a pool. Included after
 * the pool's fragment and the harness. */

/* On a fiber: submits `job`, parks, and checks that the job's completion ended the wait. */
static void run_job(struct blorp_fiber *self, struct blorp_blocking_job *job) {
    job->waiter = self;
    job->generation = blorp_wait_arm(self);
    blorp_blocking_submit(job, /* cancelled */ 0);
    blorp_fiber_park(self);
    assert(blorp_wait_outcome(self, job->generation) == BLORP_BLOCKING_COMPLETED);
}

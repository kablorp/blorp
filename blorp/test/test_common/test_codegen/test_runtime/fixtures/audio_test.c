/* Direct C11 probe of AUDIO_RING_RUNTIME (zero OS audio headers, zero framework flags).
 * Built with unmodified production PROCESS_POSIX_PRELUDE + AUDIO_RING_RUNTIME. */
#include "audio_ring_runtime.c"

#include <assert.h>
#ifdef NDEBUG
#error cases keep their assertions inside assert(), so NDEBUG would skip them
#endif
#include <stdio.h>

static struct blorp_audio_stream *make_stream(int64_t rate, int64_t ch, int64_t buf_frames, int is_input, int64_t *handle_out) {
    uint64_t cap = 0;
    assert(blorp_audio_validate_config(rate, ch, buf_frames, &cap) == 0);
    struct blorp_audio_stream *s = calloc(1, sizeof *s);
    assert(s != NULL);
    assert(blorp_audio_ring_init(&s->ring, rate, ch, cap) == 1);
    assert(blorp_audio_register(s, is_input, handle_out) == 1);
    return s;
}

static struct blorp_audio_stream *make_output(int64_t rate, int64_t ch, int64_t buf_frames, int64_t *handle_out) {
    return make_stream(rate, ch, buf_frames, 0, handle_out);
}

static struct blorp_audio_stream *make_input(int64_t rate, int64_t ch, int64_t buf_frames, int64_t *handle_out) {
    return make_stream(rate, ch, buf_frames, 1, handle_out);
}

static void destroy_stream(int64_t handle, int is_input) {
    struct blorp_audio_stream *s = blorp_audio_detach(handle, is_input);
    assert(s != NULL);
    blorp_audio_ring_destroy(&s->ring);
    free(s);
}

static void destroy_handle(int64_t handle) {
    destroy_stream(handle, 0);
}

static int case_config_bounds_and_power_of_two(void) {
    uint64_t cap = 0;
    assert(blorp_audio_validate_config(0, 2, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(-48000, 2, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(7999, 2, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(384001, 2, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(48000, 0, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(48000, -1, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(48000, 9, 2048, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(48000, 2, -1, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(48000, 2, 0, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);
    assert(blorp_audio_validate_config(48000, 2, 1048577, &cap) == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    assert(blorp_audio_validate_config(8000, 1, 1, &cap) == 0 && cap == 64);
    assert(blorp_audio_validate_config(48000, 2, 63, &cap) == 0 && cap == 64);
    assert(blorp_audio_validate_config(48000, 2, 64, &cap) == 0 && cap == 64);
    assert(blorp_audio_validate_config(48000, 2, 65, &cap) == 0 && cap == 128);
    assert(blorp_audio_validate_config(48000, 2, 2048, &cap) == 0 && cap == 2048);
    assert(blorp_audio_validate_config(48000, 2, 2049, &cap) == 0 && cap == 4096);
    assert(blorp_audio_validate_config(384000, 8, 1048575, &cap) == 0 && cap == 1048576);
    assert(blorp_audio_validate_config(384000, 8, 1048576, &cap) == 0 && cap == 1048576);
    return 0;
}

static int case_push_fill_wrap_around_and_queries(void) {
    int64_t h = 0;
    struct blorp_audio_stream *out = make_output(48000, 2, 64, &h);
    assert(blorp_audio_output_sample_rate(h) == 48000);
    assert(blorp_audio_output_channels(h) == 2);
    assert(blorp_audio_output_buffer_frames(h) == 64);
    assert(blorp_audio_writable_frames(h) == 64);
    assert(blorp_audio_queued_frames(h) == 0);
    assert(blorp_audio_underruns(h) == 0);
    assert(blorp_audio_is_connected(h) == 1);

    float in1[100];
    for (int i = 0; i < 50; i++) {
        in1[2 * i] = (float)(i + 1);
        in1[2 * i + 1] = -(float)(i + 1);
    }
    assert(blorp_audio_push_frames_raw(h, in1, 100, 0) == 50);
    assert(blorp_audio_queued_frames(h) == 50);
    assert(blorp_audio_writable_frames(h) == 14);

    float out1[60];
    blorp_audio_ring_fill(&out->ring, out1, 30);
    for (int i = 0; i < 30; i++) {
        assert(out1[2 * i] == (float)(i + 1));
        assert(out1[2 * i + 1] == -(float)(i + 1));
    }
    assert(blorp_audio_queued_frames(h) == 20);
    assert(blorp_audio_writable_frames(h) == 44);
    assert(blorp_audio_underruns(h) == 0);

    /* Wrap around: write 44 frames starting at index 50 -> 14 at tail + 30 at head. */
    float in2[100];
    for (int i = 0; i < 50; i++) {
        in2[2 * i] = (float)(1000 + i);
        in2[2 * i + 1] = -(float)(1000 + i);
    }
    assert(blorp_audio_push_frames_raw(h, in2, 100, 0) == 44);
    assert(blorp_audio_queued_frames(h) == 64);
    assert(blorp_audio_writable_frames(h) == 0);
    assert(blorp_audio_push_frames_raw(h, in2, 100, 44) == 0);

    float out2[128];
    blorp_audio_ring_fill(&out->ring, out2, 64);
    for (int i = 0; i < 20; i++) {
        assert(out2[2 * i] == (float)(31 + i));
        assert(out2[2 * i + 1] == -(float)(31 + i));
    }
    for (int i = 0; i < 44; i++) {
        assert(out2[2 * (20 + i)] == (float)(1000 + i));
        assert(out2[2 * (20 + i) + 1] == -(float)(1000 + i));
    }
    assert(blorp_audio_queued_frames(h) == 0);
    assert(blorp_audio_writable_frames(h) == 64);
    assert(blorp_audio_underruns(h) == 0);

    destroy_handle(h);
    return 0;
}

static int case_frame_offset_and_partial_trailing_frames(void) {
    int64_t h = 0;
    struct blorp_audio_stream *out = make_output(44100, 2, 64, &h);

    /* 200 complete stereo frames + 1 trailing partial sample (401 floats). */
    float src[401];
    for (int i = 0; i < 200; i++) {
        src[2 * i] = (float)(i + 1);
        src[2 * i + 1] = (float)(i + 1) * 0.5f;
    }
    src[400] = 99999.0f;

    assert(blorp_audio_push_frames_raw(h, src, 401, -1) == 0);
    assert(blorp_audio_push_frames_raw(h, src, 401, 200) == 0);
    assert(blorp_audio_push_frames_raw(h, src, 401, 201) == 0);
    assert(blorp_audio_push_frames_raw(h, src, 1, 0) == 0);

    int64_t pushed = 0;
    int64_t received = 0;
    float chunk[50]; /* 25 stereo frames */
    while (received < 200) {
        if (pushed < 200) {
            int64_t n = blorp_audio_push_frames_raw(h, src, 401, pushed);
            pushed += n;
        }
        int64_t avail = blorp_audio_queued_frames(h);
        int64_t want = avail < 25 ? avail : 25;
        assert(want > 0);
        blorp_audio_ring_fill(&out->ring, chunk, want);
        for (int64_t i = 0; i < want; i++) {
            assert(chunk[2 * i] == (float)(received + 1));
            assert(chunk[2 * i + 1] == (float)(received + 1) * 0.5f);
            received++;
        }
    }
    assert(pushed == 200);
    assert(blorp_audio_queued_frames(h) == 0);
    assert(blorp_audio_underruns(h) == 0);

    destroy_handle(h);
    return 0;
}

static int case_clear_target_is_race_free_and_skips_cleared_frames(void) {
    int64_t h = 0;
    struct blorp_audio_stream *out = make_output(48000, 2, 64, &h);

    float ones[80];
    for (int i = 0; i < 80; i++) ones[i] = 1.0f;
    assert(blorp_audio_push_frames_raw(h, ones, 80, 0) == 40);
    assert(blorp_audio_queued_frames(h) == 40);
    assert(blorp_audio_writable_frames(h) == 24);

    /* clear() immediately zeroes queued_frames while leaving writable_frames
     * unchanged until the consumer advances read_frames past clear_target. */
    blorp_audio_clear_output(h);
    assert(blorp_audio_queued_frames(h) == 0);
    assert(blorp_audio_writable_frames(h) == 24);

    float twos[20];
    for (int i = 0; i < 20; i++) twos[i] = 2.0f;
    assert(blorp_audio_push_frames_raw(h, twos, 20, 0) == 10);
    assert(blorp_audio_queued_frames(h) == 10);
    assert(blorp_audio_writable_frames(h) == 14);

    float dest[40];
    for (int i = 0; i < 40; i++) dest[i] = 9.0f;
    blorp_audio_ring_fill(&out->ring, dest, 20);
    for (int i = 0; i < 20; i++) assert(dest[i] == 2.0f);
    for (int i = 20; i < 40; i++) assert(dest[i] == 0.0f);
    assert(blorp_audio_underruns(h) == 1);
    assert(blorp_audio_queued_frames(h) == 0);
    assert(blorp_audio_writable_frames(h) == 64);

    /* Subsequent writes after read_frames > clear_target must not be skipped. */
    float threes[30];
    for (int i = 0; i < 30; i++) threes[i] = 3.0f;
    assert(blorp_audio_push_frames_raw(h, threes, 30, 0) == 15);
    assert(blorp_audio_queued_frames(h) == 15);
    blorp_audio_ring_fill(&out->ring, dest, 15);
    for (int i = 0; i < 30; i++) assert(dest[i] == 3.0f);
    assert(blorp_audio_underruns(h) == 1);

    destroy_handle(h);
    return 0;
}

static int case_pause_resume_and_underrun_zero_fill(void) {
    int64_t h = 0;
    struct blorp_audio_stream *out = make_output(48000, 2, 64, &h);

    float fives[40];
    for (int i = 0; i < 40; i++) fives[i] = 5.0f;
    assert(blorp_audio_push_frames_raw(h, fives, 40, 0) == 20);

    blorp_audio_pause_output(h);
    assert(blorp_audio_wait_output(h) == 0);
    blorp_audio_drain_output(h); /* must return immediately while paused */

    float dest[50];
    for (int i = 0; i < 50; i++) dest[i] = 9.0f;
    blorp_audio_ring_fill(&out->ring, dest, 16);
    for (int i = 0; i < 32; i++) assert(dest[i] == 0.0f);
    assert(blorp_audio_underruns(h) == 0);
    assert(blorp_audio_queued_frames(h) == 20);

    blorp_audio_resume_output(h);
    blorp_audio_ring_fill(&out->ring, dest, 25);
    for (int i = 0; i < 40; i++) assert(dest[i] == 5.0f);
    for (int i = 40; i < 50; i++) assert(dest[i] == 0.0f);
    assert(blorp_audio_underruns(h) == 1);
    assert(blorp_audio_queued_frames(h) == 0);

    /* clear() while paused still reclaims space on next consumer fill. */
    assert(blorp_audio_push_frames_raw(h, fives, 20, 0) == 10);
    blorp_audio_pause_output(h);
    blorp_audio_clear_output(h);
    assert(blorp_audio_queued_frames(h) == 0);
    blorp_audio_ring_fill(&out->ring, dest, 8);
    for (int i = 0; i < 16; i++) assert(dest[i] == 0.0f);
    assert(blorp_audio_writable_frames(h) == 64);
    assert(blorp_audio_underruns(h) == 1);

    blorp_audio_resume_output(h);
    blorp_audio_ring_fill(&out->ring, dest, 8);
    for (int i = 0; i < 16; i++) assert(dest[i] == 0.0f);
    assert(blorp_audio_underruns(h) == 2);

    destroy_handle(h);
    return 0;
}

static int case_disconnect_and_wait_output(void) {
    int64_t h = 0;
    struct blorp_audio_stream *out = make_output(48000, 2, 64, &h);

    /* Room available while connected & unpaused -> returns 1 immediately. */
    assert(blorp_audio_wait_output(h) == 1);

    /* Fill ring completely; wait_output waits <= 5ms and STILL returns 1 because connected && !paused. */
    float ones[128];
    for (int i = 0; i < 128; i++) ones[i] = 1.0f;
    assert(blorp_audio_push_frames_raw(h, ones, 128, 0) == 64);
    assert(blorp_audio_writable_frames(h) == 0);
    assert(blorp_audio_wait_output(h) == 1);

    /* Simulate hardware disconnect. */
    atomic_store_explicit(&out->ring.connected, 0, memory_order_release);
    assert(blorp_audio_is_connected(h) == 0);
    assert(blorp_audio_push_frames_raw(h, ones, 128, 0) == 0);
    assert(blorp_audio_wait_output(h) == 0);
    blorp_audio_drain_output(h); /* must return immediately */

    destroy_handle(h);
    return 0;
}

static int case_generation_tagged_stale_handles_and_device_busy(void) {
    int64_t handles[BLORP_AUDIO_MAX_STREAMS];
    for (int i = 0; i < BLORP_AUDIO_MAX_STREAMS; i++) {
        (void)make_output(48000, 2, 64, &handles[i]);
        assert(handles[i] > 0);
    }

    /* 65th stream fails registration (DeviceBusy). */
    struct blorp_audio_stream extra = {0};
    int64_t extra_h = 0;
    assert(blorp_audio_register(&extra, 0, &extra_h) == 0);

    /* Detach slot 0 and re-register -> same slot, new generation. */
    int64_t old_h = handles[0];
    destroy_handle(old_h);
    int64_t new_h = 0;
    (void)make_output(44100, 1, 128, &new_h);
    handles[0] = new_h;
    assert(new_h != old_h);
    assert(((uint64_t)new_h & 0xFFU) == ((uint64_t)old_h & 0xFFU));

    float sample[10] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f};
    assert(blorp_audio_push_frames_raw(new_h, sample, 10, 0) == 10);
    assert(blorp_audio_queued_frames(new_h) == 10);

    /* Every operation on stale old_h and bogus handles must safely no-op / return 0. */
    int64_t bad_handles[5] = {old_h, 0, -1, 5, (int64_t)((UINT64_C(1) << 8) | 64U)};
    for (int i = 0; i < 5; i++) {
        int64_t bh = bad_handles[i];
        assert(blorp_audio_output_sample_rate(bh) == 0);
        assert(blorp_audio_output_channels(bh) == 0);
        assert(blorp_audio_output_buffer_frames(bh) == 0);
        assert(blorp_audio_writable_frames(bh) == 0);
        assert(blorp_audio_queued_frames(bh) == 0);
        assert(blorp_audio_underruns(bh) == 0);
        assert(blorp_audio_is_connected(bh) == 0);
        assert(blorp_audio_push_frames_raw(bh, sample, 10, 0) == 0);
        assert(blorp_audio_wait_output(bh) == 0);
        blorp_audio_pause_output(bh);
        blorp_audio_resume_output(bh);
        blorp_audio_clear_output(bh);
        blorp_audio_drain_output(bh);
        assert(blorp_audio_detach(bh, 0) == NULL);
    }

    /* New occupant of slot 0 is untouched. */
    assert(blorp_audio_output_sample_rate(new_h) == 44100);
    assert(blorp_audio_output_channels(new_h) == 1);
    assert(blorp_audio_output_buffer_frames(new_h) == 128);
    assert(blorp_audio_queued_frames(new_h) == 10);
    assert(blorp_audio_is_connected(new_h) == 1);

    for (int i = 0; i < BLORP_AUDIO_MAX_STREAMS; i++) {
        destroy_handle(handles[i]);
    }
    return 0;
}

struct stress_ctx {
    struct blorp_audio_stream *out;
    _Atomic int producer_done;
    int64_t received;
    int64_t target;
};

static void *stress_consumer(void *arg) {
    struct stress_ctx *ctx = (struct stress_ctx *)arg;
    float chunk[32]; /* 16 stereo frames */
    int64_t expected = 1;
    while (!atomic_load_explicit(&ctx->producer_done, memory_order_acquire) ||
           blorp_audio_ring_queued(&ctx->out->ring) > 0) {
        if (blorp_audio_ring_queued(&ctx->out->ring) == 0) {
            struct timespec ts = {0, 100000L}; /* 0.1 ms */
            nanosleep(&ts, NULL);
            continue;
        }
        blorp_audio_ring_fill(&ctx->out->ring, chunk, 16);
        for (int i = 0; i < 16; i++) {
            float left = chunk[2 * i];
            float right = chunk[2 * i + 1];
            if (left == 0.0f && right == 0.0f) continue; /* tail underrun padding */
            assert(left == (float)expected);
            assert(right == -(float)expected);
            expected++;
            ctx->received++;
        }
    }
    assert(ctx->received == ctx->target);
    return NULL;
}

static int case_spsc_two_thread_stress(void) {
    int64_t h = 0;
    struct blorp_audio_stream *out = make_output(48000, 2, 64, &h);

    struct stress_ctx ctx;
    ctx.out = out;
    atomic_init(&ctx.producer_done, 0);
    ctx.received = 0;
    ctx.target = 50000;

    pthread_t consumer;
    assert(pthread_create(&consumer, NULL, stress_consumer, &ctx) == 0);

    float batch[74]; /* 37 stereo frames (non-power-of-two) */
    int64_t next_seq = 1;
    while (next_seq <= ctx.target) {
        int64_t rem = ctx.target - next_seq + 1;
        int64_t count = rem < 37 ? rem : 37;
        for (int64_t i = 0; i < count; i++) {
            batch[2 * i] = (float)(next_seq + i);
            batch[2 * i + 1] = -(float)(next_seq + i);
        }
        int64_t off = 0;
        while (off < count) {
            int64_t wrote = blorp_audio_push_frames_raw(h, batch, count * 2, off);
            if (wrote > 0) {
                off += wrote;
            } else {
                assert(blorp_audio_wait_output(h) == 1);
            }
        }
        next_seq += count;
    }

    blorp_audio_drain_output(h);
    atomic_store_explicit(&ctx.producer_done, 1, memory_order_release);
    assert(pthread_join(consumer, NULL) == 0);
    assert(ctx.received == ctx.target);

    destroy_handle(h);
    return 0;
}

static int case_capture_pull_wrap_around_and_queries(void) {
    int64_t h = 0;
    struct blorp_audio_stream *in = make_input(48000, 2, 64, &h);
    assert(blorp_audio_input_sample_rate(h) == 48000);
    assert(blorp_audio_input_channels(h) == 2);
    assert(blorp_audio_input_buffer_frames(h) == 64);
    assert(blorp_audio_readable_frames(h) == 0);
    assert(blorp_audio_overruns(h) == 0);
    assert(blorp_audio_input_is_connected(h) == 1);
    assert(blorp_audio_in_plan_pull(h, 0) == 0);
    assert(blorp_audio_in_plan_pull(h, -5) == 0);
    assert(blorp_audio_in_plan_pull(h, 16) == 0);

    /* Capture 50 stereo frames. */
    float src1[100];
    for (int i = 0; i < 50; i++) {
        src1[2 * i] = (float)(i + 1);
        src1[2 * i + 1] = -(float)(i + 1);
    }
    blorp_audio_ring_capture_raw(&in->ring, src1, 50);
    assert(blorp_audio_readable_frames(h) == 50);
    assert(blorp_audio_overruns(h) == 0);

    /* Edge cases: max_frames <= 0, max_samples < channels, overflow-safe INT64_MAX. */
    assert(blorp_audio_in_plan_pull(h, 0) == 0);
    assert(blorp_audio_in_plan_pull(h, -1) == 0);
    assert(blorp_audio_in_plan_pull(h, INT64_MAX) == 100);
    assert(blorp_audio_in_plan_pull(h, 30) == 60);

    float out1[60];
    assert(blorp_audio_pull_frames_raw(h, out1, 0) == 0);
    assert(blorp_audio_pull_frames_raw(h, out1, -4) == 0);
    assert(blorp_audio_pull_frames_raw(h, out1, 1) == 0); /* < channels (2) */
    assert(blorp_audio_readable_frames(h) == 50);

    /* Partial pull: max_frames < readable (30 of 50 frames). */
    assert(blorp_audio_pull_frames_raw(h, out1, 60) == 60);
    for (int i = 0; i < 30; i++) {
        assert(out1[2 * i] == (float)(i + 1));
        assert(out1[2 * i + 1] == -(float)(i + 1));
    }
    assert(blorp_audio_readable_frames(h) == 20);

    /* Wrap around: write 44 frames starting at index 50 -> 14 at tail + 30 at head. */
    float src2[88];
    for (int i = 0; i < 44; i++) {
        src2[2 * i] = (float)(1000 + i);
        src2[2 * i + 1] = -(float)(1000 + i);
    }
    blorp_audio_ring_capture_raw(&in->ring, src2, 44);
    assert(blorp_audio_readable_frames(h) == 64);
    assert(blorp_audio_overruns(h) == 0);

    /* Pull more than readable (max_frames > readable, and INT64_MAX). */
    assert(blorp_audio_in_plan_pull(h, 500) == 128);
    float out2[128];
    assert(blorp_audio_pull_frames_raw(h, out2, INT64_MAX) == 128);
    for (int i = 0; i < 20; i++) {
        assert(out2[2 * i] == (float)(31 + i));
        assert(out2[2 * i + 1] == -(float)(31 + i));
    }
    for (int i = 0; i < 44; i++) {
        assert(out2[2 * (20 + i)] == (float)(1000 + i));
        assert(out2[2 * (20 + i) + 1] == -(float)(1000 + i));
    }
    assert(blorp_audio_readable_frames(h) == 0);
    assert(blorp_audio_overruns(h) == 0);

    destroy_stream(h, 1);
    return 0;
}

static int case_capture_overruns_pause_clear_and_wait(void) {
    int64_t h = 0;
    struct blorp_audio_stream *in = make_input(48000, 2, 64, &h);

    /* wait_input when readable == 0 and connected & unpaused sleeps <= 5ms and returns 1. */
    assert(blorp_audio_wait_input(h) == 1);

    float ones[128];
    for (int i = 0; i < 128; i++) ones[i] = 1.0f;

    /* Write 54 frames, then attempt 20 more -> 10 fit, 10 overflow -> overruns == 1. */
    blorp_audio_ring_capture_raw(&in->ring, ones, 54);
    assert(blorp_audio_readable_frames(h) == 54);
    assert(blorp_audio_overruns(h) == 0);

    float twos[40];
    for (int i = 0; i < 40; i++) twos[i] = 2.0f;
    blorp_audio_ring_capture_raw(&in->ring, twos, 20);
    assert(blorp_audio_readable_frames(h) == 64);
    assert(blorp_audio_overruns(h) == 1);

    /* Ring completely full -> another capture increments overruns to 2. */
    blorp_audio_ring_capture_raw(&in->ring, twos, 10);
    assert(blorp_audio_readable_frames(h) == 64);
    assert(blorp_audio_overruns(h) == 2);

    /* wait_input when readable > 0 returns 1 immediately. */
    assert(blorp_audio_wait_input(h) == 1);

    /* pause_input drops incoming frames WITHOUT incrementing overruns. */
    blorp_audio_pause_input(h);
    assert(blorp_audio_wait_input(h) == 0);
    blorp_audio_ring_capture_raw(&in->ring, twos, 16);
    assert(blorp_audio_overruns(h) == 2);
    assert(blorp_audio_readable_frames(h) == 64);

    /* clear_input immediately zeroes readable_frames and immediately reclaims full space. */
    blorp_audio_clear_input(h);
    assert(blorp_audio_readable_frames(h) == 0);
    blorp_audio_resume_input(h);

    float threes[128];
    for (int i = 0; i < 128; i++) threes[i] = 3.0f;
    blorp_audio_ring_capture_raw(&in->ring, threes, 64);
    assert(blorp_audio_readable_frames(h) == 64);
    assert(blorp_audio_overruns(h) == 2);

    /* Disconnect: wait_input returns 0, input_is_connected returns 0, buffered frames still readable. */
    atomic_store_explicit(&in->ring.connected, 0, memory_order_release);
    assert(blorp_audio_input_is_connected(h) == 0);
    assert(blorp_audio_wait_input(h) == 0);
    float pulled[128];
    assert(blorp_audio_pull_frames_raw(h, pulled, 128) == 128);
    for (int i = 0; i < 128; i++) assert(pulled[i] == 3.0f);
    assert(blorp_audio_readable_frames(h) == 0);

    destroy_stream(h, 1);
    return 0;
}

static int case_cross_direction_handle_rejection(void) {
    int64_t h_out = 0, h_in = 0;
    struct blorp_audio_stream *out = make_output(48000, 2, 64, &h_out);
    struct blorp_audio_stream *in = make_input(44100, 1, 128, &h_in);
    (void)out;

    float sample[8] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f};
    assert(blorp_audio_push_frames_raw(h_out, sample, 8, 0) == 4);
    blorp_audio_ring_capture_raw(&in->ring, sample, 4);

    /* Calling EVERY input op with an output handle fails safely and leaves output untouched. */
    float scratch[8] = {0};
    assert(blorp_audio_input_sample_rate(h_out) == 0);
    assert(blorp_audio_input_channels(h_out) == 0);
    assert(blorp_audio_input_buffer_frames(h_out) == 0);
    assert(blorp_audio_readable_frames(h_out) == 0);
    assert(blorp_audio_overruns(h_out) == 0);
    assert(blorp_audio_input_is_connected(h_out) == 0);
    assert(blorp_audio_in_plan_pull(h_out, 4) == 0);
    assert(blorp_audio_pull_frames_raw(h_out, scratch, 8) == 0);
    assert(blorp_audio_wait_input(h_out) == 0);
    blorp_audio_pause_input(h_out);
    blorp_audio_resume_input(h_out);
    blorp_audio_clear_input(h_out);
    assert(blorp_audio_detach(h_out, 1) == NULL);

    /* Output handle is completely unaffected. */
    assert(blorp_audio_output_sample_rate(h_out) == 48000);
    assert(blorp_audio_output_channels(h_out) == 2);
    assert(blorp_audio_output_buffer_frames(h_out) == 64);
    assert(blorp_audio_queued_frames(h_out) == 4);
    assert(blorp_audio_is_connected(h_out) == 1);

    /* Calling EVERY output op with an input handle fails safely and leaves input untouched. */
    assert(blorp_audio_output_sample_rate(h_in) == 0);
    assert(blorp_audio_output_channels(h_in) == 0);
    assert(blorp_audio_output_buffer_frames(h_in) == 0);
    assert(blorp_audio_writable_frames(h_in) == 0);
    assert(blorp_audio_queued_frames(h_in) == 0);
    assert(blorp_audio_underruns(h_in) == 0);
    assert(blorp_audio_is_connected(h_in) == 0);
    assert(blorp_audio_push_frames_raw(h_in, sample, 8, 0) == 0);
    assert(blorp_audio_wait_output(h_in) == 0);
    blorp_audio_drain_output(h_in);
    blorp_audio_pause_output(h_in);
    blorp_audio_resume_output(h_in);
    blorp_audio_clear_output(h_in);
    assert(blorp_audio_detach(h_in, 0) == NULL);

    /* Input handle is completely unaffected. */
    assert(blorp_audio_input_sample_rate(h_in) == 44100);
    assert(blorp_audio_input_channels(h_in) == 1);
    assert(blorp_audio_input_buffer_frames(h_in) == 128);
    assert(blorp_audio_readable_frames(h_in) == 4);
    assert(blorp_audio_input_is_connected(h_in) == 1);

    /* Destroy input handle and verify stale input handle rejects every input op. */
    destroy_stream(h_in, 1);
    int64_t bad_in[4] = {h_in, 0, -1, (int64_t)((UINT64_C(1) << 8) | 64U)};
    for (int i = 0; i < 4; i++) {
        int64_t bh = bad_in[i];
        assert(blorp_audio_input_sample_rate(bh) == 0);
        assert(blorp_audio_input_channels(bh) == 0);
        assert(blorp_audio_input_buffer_frames(bh) == 0);
        assert(blorp_audio_readable_frames(bh) == 0);
        assert(blorp_audio_overruns(bh) == 0);
        assert(blorp_audio_input_is_connected(bh) == 0);
        assert(blorp_audio_in_plan_pull(bh, 8) == 0);
        assert(blorp_audio_pull_frames_raw(bh, scratch, 8) == 0);
        assert(blorp_audio_wait_input(bh) == 0);
        blorp_audio_pause_input(bh);
        blorp_audio_resume_input(bh);
        blorp_audio_clear_input(bh);
        assert(blorp_audio_detach(bh, 1) == NULL);
    }

    destroy_handle(h_out);
    return 0;
}

struct capture_stress_ctx {
    struct blorp_audio_stream *in;
    _Atomic int producer_done;
    int64_t target;
};

static void *capture_stress_producer(void *arg) {
    struct capture_stress_ctx *ctx = (struct capture_stress_ctx *)arg;
    float batch[58]; /* 29 stereo frames (non-power-of-two) */
    int64_t next_seq = 1;
    while (next_seq <= ctx->target) {
        uint64_t w = atomic_load_explicit(&ctx->in->ring.written_frames, memory_order_relaxed);
        uint64_t rd = atomic_load_explicit(&ctx->in->ring.read_frames, memory_order_acquire);
        uint64_t room = ctx->in->ring.capacity - (w - rd);
        if (room == 0) {
            struct timespec ts = {0, 100000L}; /* 0.1 ms */
            nanosleep(&ts, NULL);
            continue;
        }
        int64_t rem = ctx->target - next_seq + 1;
        int64_t count = rem < 29 ? rem : 29;
        if ((uint64_t)count > room) count = (int64_t)room;
        for (int64_t i = 0; i < count; i++) {
            batch[2 * i] = (float)(next_seq + i);
            batch[2 * i + 1] = -(float)(next_seq + i);
        }
        blorp_audio_ring_capture_raw(&ctx->in->ring, batch, count);
        next_seq += count;
    }
    atomic_store_explicit(&ctx->producer_done, 1, memory_order_release);
    return NULL;
}

static int case_spsc_capture_two_thread_stress(void) {
    int64_t h = 0;
    struct blorp_audio_stream *in = make_input(48000, 2, 64, &h);

    struct capture_stress_ctx ctx;
    ctx.in = in;
    atomic_init(&ctx.producer_done, 0);
    ctx.target = 50000;

    pthread_t producer;
    assert(pthread_create(&producer, NULL, capture_stress_producer, &ctx) == 0);

    float chunk[74]; /* up to 37 stereo frames */
    int64_t expected = 1;
    while (expected <= ctx.target) {
        int64_t planned = blorp_audio_in_plan_pull(h, 37);
        if (planned == 0) {
            assert(blorp_audio_wait_input(h) == 1);
            continue;
        }
        assert(planned <= 74 && planned % 2 == 0);
        int64_t got = blorp_audio_pull_frames_raw(h, chunk, planned);
        assert(got == planned);
        int64_t frames = got / 2;
        for (int64_t i = 0; i < frames; i++) {
            assert(chunk[2 * i] == (float)expected);
            assert(chunk[2 * i + 1] == -(float)expected);
            expected++;
        }
    }

    assert(pthread_join(producer, NULL) == 0);
    assert(blorp_audio_readable_frames(h) == 0);
    assert(blorp_audio_overruns(h) == 0);

    destroy_stream(h, 1);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: audio_test CASE\n", stderr);
        return 2;
    }
    const char *name = argv[1];
    if (strcmp(name, "config_bounds_and_power_of_two") == 0) return case_config_bounds_and_power_of_two();
    if (strcmp(name, "push_fill_wrap_around_and_queries") == 0) return case_push_fill_wrap_around_and_queries();
    if (strcmp(name, "frame_offset_and_partial_trailing_frames") == 0) return case_frame_offset_and_partial_trailing_frames();
    if (strcmp(name, "clear_target_is_race_free_and_skips_cleared_frames") == 0) return case_clear_target_is_race_free_and_skips_cleared_frames();
    if (strcmp(name, "pause_resume_and_underrun_zero_fill") == 0) return case_pause_resume_and_underrun_zero_fill();
    if (strcmp(name, "disconnect_and_wait_output") == 0) return case_disconnect_and_wait_output();
    if (strcmp(name, "generation_tagged_stale_handles_and_device_busy") == 0) return case_generation_tagged_stale_handles_and_device_busy();
    if (strcmp(name, "spsc_two_thread_stress") == 0) return case_spsc_two_thread_stress();
    if (strcmp(name, "capture_pull_wrap_around_and_queries") == 0) return case_capture_pull_wrap_around_and_queries();
    if (strcmp(name, "capture_overruns_pause_clear_and_wait") == 0) return case_capture_overruns_pause_clear_and_wait();
    if (strcmp(name, "cross_direction_handle_rejection") == 0) return case_cross_direction_handle_rejection();
    if (strcmp(name, "spsc_capture_two_thread_stress") == 0) return case_spsc_capture_two_thread_stress();
    fprintf(stderr, "unknown audio_test case: %s\n", name);
    return 2;
}

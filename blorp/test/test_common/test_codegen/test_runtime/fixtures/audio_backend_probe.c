/* Compile-check and silent invalid-config probe of AUDIO_BACKEND_RUNTIME.
 * Links with -framework AudioToolbox on macOS / -ldl on Linux; NEVER opens
 * real OS audio hardware because invalid configs fail validation first. */
#include "audio_backend_runtime.c"

#include <assert.h>
#ifdef NDEBUG
#error probe keeps assertions inside assert()
#endif

int main(void) {
    int64_t handle = 123;
    int64_t err = 0;

    assert(blorp_audio_open_output(0, 2, 2048, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    err = 0;
    assert(blorp_audio_open_output(48000, 0, 2048, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    err = 0;
    assert(blorp_audio_open_output(48000, 2, 0, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    err = 0;
    assert(blorp_audio_open_output(48000, 2, 1048577, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    blorp_audio_close_output(0);
    blorp_audio_close_output(-1);

    err = 0;
    assert(blorp_audio_open_input(0, 2, 2048, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    err = 0;
    assert(blorp_audio_open_input(48000, 0, 2048, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    err = 0;
    assert(blorp_audio_open_input(48000, 2, 0, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    err = 0;
    assert(blorp_audio_open_input(48000, 2, 1048577, &handle, &err) == 0);
    assert(err == BLORP_AUDIO_ERR_UNSUPPORTED_CONFIG);

    blorp_audio_close_input(0);
    blorp_audio_close_input(-1);
    return 0;
}

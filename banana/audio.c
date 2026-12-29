/* The engine's audio thread mixes stereo at 48 kHz. Bound the SDL queue
 * so a disconnected device cannot stall engine shutdown indefinitely. */
#include "audio/device.h"
#include <SDL.h>
#include <stdio.h>

static SDL_AudioDeviceID stream;
static u32 bytes, blocks, non_silent;
int osk_audio_device_open(u32 grain) {
    SDL_AudioSpec want = {.freq = 48000, .format = AUDIO_S16SYS, .channels = 2, .samples = (Uint16)grain};
    stream = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (!stream) {
        static int reported;
        if (!reported++)
            fprintf(stderr, "audio: %s\n", SDL_GetError());
        return -1;
    }
    bytes = grain * 4;
    fprintf(stderr, "audio: %s stereo 48000, %u frames per block\n", SDL_GetCurrentAudioDriver(), grain);
    SDL_PauseAudioDevice(stream, 0);
    return 0;
}
int osk_audio_device_write(const s16 *buf) {
    Uint32 start = SDL_GetTicks();
    while (SDL_GetQueuedAudioSize(stream) >= 3 * bytes) {
        if (SDL_GetTicks() - start > 200)
            return -1;
        SDL_Delay(1);
    }
    blocks++;
    for (u32 i = 0; i < bytes / 2; i++) {
        if (buf[i] < -3 || buf[i] > 3) {
            non_silent++;
            break;
        }
    }
    return SDL_QueueAudio(stream, buf, bytes);
}
void osk_audio_device_close(void) {
    fprintf(stderr, "audio: %u blocks, %u with signal\n", blocks, non_silent);
    SDL_CloseAudioDevice(stream);
    stream = 0;
}

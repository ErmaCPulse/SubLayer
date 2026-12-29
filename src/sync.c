#include "sync.h"

double sync_fps_factor(double fps_src, double fps_film) {
    if (fps_src <= 0 || fps_film <= 0) return 1.0;
    if (fps_src < 10 || fps_src > 120) return 1.0;
    if (fps_film < 10 || fps_film > 120) return 1.0;
    return fps_src / fps_film;
}

double sync_rescale(SrtFile *subs, double factor) {
    if (!subs || factor <= 0) return 1.0;
    if (factor == 1.0) return 1.0;
    for (size_t i = 0; i < subs->count; i++) {
        subs->cues[i].start_ms = (long)(subs->cues[i].start_ms * factor + 0.5);
        subs->cues[i].end_ms = (long)(subs->cues[i].end_ms * factor + 0.5);
    }
    return factor;
}

const SrtCue *sync_lookup(const SrtFile *subs, long player_ms, long delay_ms) {
    if (!subs || subs->count == 0) return NULL;
    long t = player_ms + delay_ms;
    if (t < 0) return NULL;
    for (size_t i = 0; i < subs->count; i++) {
        if (t >= subs->cues[i].start_ms && t <= subs->cues[i].end_ms)
            return &subs->cues[i];
    }
    return NULL;
}

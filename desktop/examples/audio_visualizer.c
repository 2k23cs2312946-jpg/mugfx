/* audio_visualizer.c — 38. Audio-reactive FFT & terrain visualizer. */
#include "lab_app.h"
#include "shaders_audio_visualizer.h"

static void av_tick(float t_sec, float dt, uint32_t frame, LabPush *pc, void *user)
{
    (void)dt; (void)frame; (void)user;
    /* Deterministic rhythmic synth envelope (~124 BPM) so headless shots pop */
    float beat_phase = fmodf(t_sec * (124.0f / 60.0f), 1.0f);
    float beat = expf(-beat_phase * 5.5f);
    float bass = 0.55f + 0.45f * beat;
    float mid  = 0.50f + 0.35f * sinf(t_sec * 4.2f) * sinf(t_sec * 1.7f);
    float high = 0.42f + 0.38f * fabsf(sinf(t_sec * 7.8f + 0.7f));
    pc->params[0] = bass;
    pc->params[1] = mid;
    pc->params[2] = high;
    pc->params[3] = beat;
}

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 38. Audio-Reactive Visualizer",
        .frag_blob = &SH_AUDIO_VISUALIZER_FS_AUDIO_VISUALIZER,
        .exposure = 1.0f, .bloom_amt = 0.45f, .bloom_thresh = 0.70f, .vignette = 0.42f,
        .tick = av_tick,
        .shot_frames = 18u,
    };
    return lab_run(argc, argv, &cfg);
}

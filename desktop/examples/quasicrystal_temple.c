/* quasicrystal_temple.c — 37. Kaleidoscope / quasicrystal temple (proc_patterns.slang). */
#include "lab_app.h"
#include "shaders_quasicrystal_temple.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 37. Kaleidoscope / Quasicrystal Temple",
        .frag_blob = &SH_QUASICRYSTAL_TEMPLE_FS_QUASICRYSTAL_TEMPLE,
        .orbit_deg = 18.0f, .elev_deg = 15.0f, .distance = 7.4f, .target_y = 0.55f,
        .exposure = 1.0f, .bloom_amt = 0.42f, .bloom_thresh = 0.72f, .vignette = 0.50f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

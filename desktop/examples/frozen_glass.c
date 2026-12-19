/* frozen_glass.c — 33. Frozen glass / frost crystals (proc_ca.slang + proc_voronoi.slang). */
#include "lab_app.h"
#include "shaders_frozen_glass.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 33. Frozen Glass / Frost Crystals",
        .frag_blob = &SH_FROZEN_GLASS_FS_FROZEN_GLASS,
        .cs_init_blob = &SH_FROZEN_GLASS_CS_FROST_INIT,
        .cs_step_blob = &SH_FROZEN_GLASS_CS_FROST_STEP,
        .state_w = 256u, .state_h = 144u, .state_wg = 8u,
        .warmup_steps = 48u, .steps_per_frame = 2u,
        .exposure = 1.05f, .bloom_amt = 0.25f, .bloom_thresh = 0.85f, .vignette = 0.45f,
        .shot_frames = 8u,
    };
    return lab_run(argc, argv, &cfg);
}

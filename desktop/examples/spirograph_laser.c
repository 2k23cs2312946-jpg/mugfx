/* spirograph_laser.c — 40. Spirograph / kinetic laser plot (proc_curves.slang). */
#include "lab_app.h"
#include "shaders_spirograph_laser.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 40. Spirograph / Kinetic Laser Plot",
        .frag_blob = &SH_SPIROGRAPH_LASER_FS_SPIROGRAPH_LASER,
        .cs_init_blob = &SH_SPIROGRAPH_LASER_CS_LASER_INIT,
        .cs_step_blob = &SH_SPIROGRAPH_LASER_CS_LASER_STEP,
        .state_w = 640u, .state_h = 360u, .state_wg = 8u,
        .warmup_steps = 240u, .steps_per_frame = 4u,
        .exposure = 1.05f, .bloom_amt = 0.52f, .bloom_thresh = 0.45f, .vignette = 0.45f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

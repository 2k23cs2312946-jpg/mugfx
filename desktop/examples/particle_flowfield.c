/* particle_flowfield.c — 35. Strange-attractor / particle flowfield. */
#include "lab_app.h"
#include "shaders_particle_flowfield.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 35. Strange-Attractor / Particle Flowfield",
        .frag_blob = &SH_PARTICLE_FLOWFIELD_FS_PARTICLE_FLOWFIELD,
        .cs_init_blob = &SH_PARTICLE_FLOWFIELD_CS_FLOW_INIT,
        .cs_step_blob = &SH_PARTICLE_FLOWFIELD_CS_FLOW_STEP,
        .state_w = 640u, .state_h = 360u, .state_wg = 8u,
        .warmup_steps = 110u, .steps_per_frame = 2u,
        .exposure = 1.05f, .bloom_amt = 0.55f, .bloom_thresh = 0.55f, .vignette = 0.50f,
        .shot_frames = 8u,
    };
    return lab_run(argc, argv, &cfg);
}

/* reaction_diffusion.c — 34. Gray-Scott reaction-diffusion sculpture. */
#include "lab_app.h"
#include "shaders_reaction_diffusion.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 34. Reaction-Diffusion Sculpture (Gray-Scott)",
        .frag_blob = &SH_REACTION_DIFFUSION_FS_REACTION_DIFFUSION,
        .cs_init_blob = &SH_REACTION_DIFFUSION_CS_RD_INIT,
        .cs_step_blob = &SH_REACTION_DIFFUSION_CS_RD_STEP,
        .state_w = 256u, .state_h = 256u, .state_wg = 8u,
        .warmup_steps = 800u, .steps_per_frame = 8u,
        .orbit_deg = 24.0f, .elev_deg = 16.0f, .distance = 4.9f, .target_y = -0.1f,
        .exposure = 1.0f, .bloom_amt = 0.18f, .bloom_thresh = 1.05f, .vignette = 0.45f,
        .params = { 0.0545f, 0.062f, 0.0f, 0.0f }, /* coral F, k */
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

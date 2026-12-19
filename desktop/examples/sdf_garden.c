/* sdf_garden.c — 36. SDF morphing garden / metaballs (sdf.slang). */
#include "lab_app.h"
#include "shaders_sdf_garden.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 36. SDF Morphing Garden / Metaballs",
        .frag_blob = &SH_SDF_GARDEN_FS_SDF_GARDEN,
        .orbit_deg = 26.0f, .elev_deg = 17.0f, .distance = 6.2f, .target_y = 0.25f,
        .exposure = 1.0f, .bloom_amt = 0.24f, .bloom_thresh = 0.92f, .vignette = 0.42f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

/* kintsugi_ceramic.c — 32. Kintsugi ceramic (proc_voronoi.slang). */
#include "lab_app.h"
#include "shaders_kintsugi_ceramic.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 32. Kintsugi Ceramic",
        .frag_blob = &SH_KINTSUGI_CERAMIC_FS_KINTSUGI_CERAMIC,
        .orbit_deg = 28.0f, .elev_deg = 16.0f, .distance = 4.6f, .target_y = -0.05f,
        .exposure = 1.05f, .bloom_amt = 0.22f, .bloom_thresh = 0.95f, .vignette = 0.55f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

/* volumetric_clouds.c — 39. Volumetric cumulus clouds & god-rays. */
#include "lab_app.h"
#include "shaders_volumetric_clouds.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 39. Procedural Clouds & God-Rays",
        .frag_blob = &SH_VOLUMETRIC_CLOUDS_FS_VOLUMETRIC_CLOUDS,
        .exposure = 0.95f, .bloom_amt = 0.34f, .bloom_thresh = 0.85f, .vignette = 0.35f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

/* voxel_diorama.c — Procedural 3D DDA voxel floating island diorama. */
#include "lab_app.h"
#include "shaders_voxel_diorama.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: Voxel Diorama (DDA Raymarch)",
        .frag_blob = &SH_VOXEL_DIORAMA_FS_VOXEL_DIORAMA,
        .orbit_deg = 38.0f, .elev_deg = 24.0f, .distance = 30.0f, .target_y = 0.5f,
        .exposure = 1.0f, .bloom_amt = 0.22f, .bloom_thresh = 0.95f, .vignette = 0.32f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

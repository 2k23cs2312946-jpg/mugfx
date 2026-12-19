/* soap_bubble.c — 31. Iridescent soap bubble / opal (optics.slang). */
#include "lab_app.h"
#include "shaders_soap_bubble.h"

int main(int argc, char **argv)
{
    LabConfig cfg = {
        .title = "mu_lib: 31. Iridescent Soap Bubble / Opal",
        .frag_blob = &SH_SOAP_BUBBLE_FS_SOAP_BUBBLE,
        .orbit_deg = 22.0f, .elev_deg = 12.0f, .distance = 5.4f, .target_y = 0.2f,
        .exposure = 1.05f, .bloom_amt = 0.26f, .bloom_thresh = 0.90f, .vignette = 0.55f,
        .shot_frames = 6u,
    };
    return lab_run(argc, argv, &cfg);
}

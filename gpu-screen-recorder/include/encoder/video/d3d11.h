#ifndef GSR_ENCODER_VIDEO_D3D11_H
#define GSR_ENCODER_VIDEO_D3D11_H

#ifdef _WIN32

#include "video.h"

typedef struct {
    gsr_egl *egl;
    gsr_color_depth color_depth;
    bool yuv444;
    bool use_d3d11_hwframes; /* true for zero-copy AV_PIX_FMT_D3D11, false for sw NV12/P010 upload */
} gsr_video_encoder_d3d11_params;

gsr_video_encoder* gsr_video_encoder_d3d11_create(const gsr_video_encoder_d3d11_params *params);

#endif /* _WIN32 */

#endif /* GSR_ENCODER_VIDEO_D3D11_H */

#ifndef GSR_CODEC_QUERY_D3D11_H
#define GSR_CODEC_QUERY_D3D11_H

#ifdef _WIN32

#include "codec_query.h"
#include "../defs.h"
#include <stdbool.h>

bool gsr_get_supported_video_codecs_d3d11(gsr_supported_video_codecs *video_codecs, gsr_gpu_vendor vendor, bool cleanup);
const char* gsr_d3d11_get_encoder_name(gsr_video_codec video_codec, gsr_gpu_vendor vendor);

#endif /* _WIN32 */

#endif /* GSR_CODEC_QUERY_D3D11_H */

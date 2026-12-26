/*
 * Local socket protocol between sweet_camera_host and face_auth_host.
 * Abstract unix socket: "sweetcam_face" (SOCK_STREAM).
 */
#ifndef SWEETCAM_FACE_PROTO_H
#define SWEETCAM_FACE_PROTO_H

#include <stdint.h>

#define SC_FACE_SOCKET_NAME "sweetcam_face"

enum {
    SC_FACE_CMD_START = 1,
    SC_FACE_CMD_STOP  = 2,
};

#define SC_FACE_FRAME_MAGIC 0x53434631u /* 'SCF1' */

struct sc_face_frame_hdr {
    uint32_t magic;
    uint32_t w;
    uint32_t h;
    uint32_t y_len;
    uint32_t uv_len;
    int32_t active_w;
    int32_t active_h;
    int32_t orientation;
    uint8_t n_faces;
    uint8_t face_score;
    uint8_t pad[2];
    int32_t face_rect[4]; /* left, top, right, bottom in active array coords */
};

#endif

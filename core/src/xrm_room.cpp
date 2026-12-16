#include "xrm_internal.hpp"

#include <cmath>

namespace xrm {

namespace {

inline xrm_vec3_t v_add(xrm_vec3_t a, xrm_vec3_t b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline xrm_vec3_t v_mul(xrm_vec3_t a, float s)      { return {a.x * s, a.y * s, a.z * s}; }

} // namespace

xrm_vec3_t resolve_anchor_position(const xrm_room_state_t& room,
                                   xrm_anchor_t anchor,
                                   xrm_vec3_t local_pos) {
    const auto& s = room.screen;
    switch (anchor) {
        case XRM_ANCHOR_SCREEN_FRAME: {
            // local_pos.x, y are normalized UV [-1..1] on screen; z is meters forward toward viewer
            const xrm_vec3_t rx = v_mul(s.right,  local_pos.x * (s.width_m * 0.5f));
            const xrm_vec3_t uy = v_mul(s.up,     local_pos.y * (s.height_m * 0.5f));
            const xrm_vec3_t nz = v_mul(s.normal, local_pos.z);
            return v_add(s.center, v_add(rx, v_add(uy, nz)));
        }
        case XRM_ANCHOR_SCREEN_WALL: {
            const xrm_vec3_t rx = v_mul(s.right, local_pos.x * (s.width_m * 0.5f));
            const xrm_vec3_t uy = v_mul(s.up,    local_pos.y * (s.height_m * 0.5f));
            return v_add(s.center, v_add(rx, uy));
        }
        case XRM_ANCHOR_FLOOR: {
            return {s.center.x + local_pos.x, room.floor_y_m + local_pos.y, s.center.z + local_pos.z};
        }
        case XRM_ANCHOR_CEILING: {
            return {room.viewer_head_pos.x + local_pos.x, room.ceiling_y_m + local_pos.y,
                    room.viewer_head_pos.z + local_pos.z};
        }
        case XRM_ANCHOR_ROOM_BOUNDS: {
            return v_add(room.viewer_head_pos, local_pos);
        }
        case XRM_ANCHOR_VIEWER_HEAD: {
            return v_add(room.viewer_head_pos, local_pos);
        }
        case XRM_ANCHOR_VIEWER_PALM: {
            return v_add(room.viewer_palm_pos, local_pos);
        }
    }
    return s.center;
}

} // namespace xrm

extern "C" void xrm_screen_from_two_corners(xrm_vec3_t top_left, xrm_vec3_t bottom_right,
                                            xrm_vec3_t viewer_pos, xrm_screen_frame_t* out_screen) {
    if (!out_screen) return;

    const xrm_vec3_t center{
        0.5f * (top_left.x + bottom_right.x),
        0.5f * (top_left.y + bottom_right.y),
        0.5f * (top_left.z + bottom_right.z)
    };

    // Assume gravity-aligned vertical screen (standard wall TV / projector)
    const xrm_vec3_t world_up{0.0f, 1.0f, 0.0f};
    const xrm_vec3_t horiz{bottom_right.x - top_left.x, 0.0f, bottom_right.z - top_left.z};
    const float width = std::sqrt(horiz.x * horiz.x + horiz.z * horiz.z);
    const float height = std::fabs(top_left.y - bottom_right.y);

    const xrm_vec3_t right = (width > 1e-4f)
        ? xrm_vec3_t{horiz.x / width, 0.0f, horiz.z / width}
        : xrm_vec3_t{1.0f, 0.0f, 0.0f};

    // Normal orthogonal to right & up, oriented toward viewer
    xrm_vec3_t normal{
        right.y * world_up.z - right.z * world_up.y,
        right.z * world_up.x - right.x * world_up.z,
        right.x * world_up.y - right.y * world_up.x
    };
    const xrm_vec3_t to_viewer{
        viewer_pos.x - center.x,
        viewer_pos.y - center.y,
        viewer_pos.z - center.z
    };
    const float dot = normal.x * to_viewer.x + normal.y * to_viewer.y + normal.z * to_viewer.z;
    if (dot < 0.0f) {
        normal.x = -normal.x;
        normal.y = -normal.y;
        normal.z = -normal.z;
    }

    out_screen->center   = center;
    out_screen->right    = right;
    out_screen->up       = world_up;
    out_screen->normal   = normal;
    out_screen->width_m  = width;
    out_screen->height_m = height;
}

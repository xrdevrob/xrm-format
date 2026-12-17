#ifndef XRM_H
#define XRM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XRM_API_VERSION_MAJOR 1
#define XRM_API_VERSION_MINOR 1

#define XRM_MAX_LIGHTING_ZONES 64
#define XRM_MAX_ACTIVE_EVENTS  32
#define XRM_ID_MAX_LEN         64
#define XRM_URI_MAX_LEN        192

typedef enum xrm_error_t {
    XRM_OK = 0,
    XRM_ERR_INVALID_ARG = -1,
    XRM_ERR_IO = -2,
    XRM_ERR_BAD_ARCHIVE = -3,
    XRM_ERR_BAD_MANIFEST = -4,
    XRM_ERR_BAD_TRACK = -5,
    XRM_ERR_NOT_FOUND = -6
} xrm_error_t;

typedef enum xrm_anchor_t {
    XRM_ANCHOR_SCREEN_FRAME = 0,
    XRM_ANCHOR_SCREEN_WALL  = 1,
    XRM_ANCHOR_FLOOR        = 2,
    XRM_ANCHOR_CEILING      = 3,
    XRM_ANCHOR_ROOM_BOUNDS  = 4,
    XRM_ANCHOR_VIEWER_HEAD  = 5,
    XRM_ANCHOR_VIEWER_PALM  = 6
} xrm_anchor_t;

typedef enum xrm_event_type_t {
    XRM_EVENT_UNKNOWN = 0,
    XRM_EVENT_ROOM_SHADER = 1,
    XRM_EVENT_ENTITY_SPAWN = 2,
    XRM_EVENT_ENVIRONMENT_TRANSITION = 3,
    XRM_EVENT_HAPTIC = 4,
    XRM_EVENT_ATMOSPHERIC_FIELD = 5,   /* v1.1: parametric GPU particle/weather field (rain, snow, embers, starfield, bubbles) */
    XRM_EVENT_SURFACE_PROJECTION = 6,  /* v1.1: light/caustic/foliage/shockwave projection onto room planes */
    XRM_EVENT_PORTAL_WORLD = 7         /* v1.1: .spz 3D Gaussian Splat portal window + optional step-inside world */
} xrm_event_type_t;

typedef enum xrm_sync_state_t {
    XRM_SYNC_UNLOCKED = 0,
    XRM_SYNC_LOCKING  = 1,
    XRM_SYNC_LOCKED   = 2,
    XRM_SYNC_PAUSED   = 3
} xrm_sync_state_t;

typedef struct xrm_vec3_t {
    float x;
    float y;
    float z;
} xrm_vec3_t;

typedef struct xrm_rgb_t {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} xrm_rgb_t;

typedef struct xrm_screen_frame_t {
    xrm_vec3_t center;    /* Center of TV / projector / virtual screen in world meters */
    xrm_vec3_t right;     /* Unit vector pointing screen-right */
    xrm_vec3_t up;        /* Unit vector pointing screen-up */
    xrm_vec3_t normal;    /* Unit vector pointing out of the screen toward the viewer */
    float      width_m;   /* Physical or virtual screen width in meters */
    float      height_m;  /* Physical or virtual screen height in meters */
} xrm_screen_frame_t;

typedef struct xrm_room_state_t {
    xrm_screen_frame_t screen;
    float              floor_y_m;
    float              ceiling_y_m;
    xrm_vec3_t         viewer_head_pos;
    xrm_vec3_t         viewer_head_forward;
    xrm_vec3_t         viewer_palm_pos;
    bool               viewer_palm_open;
} xrm_room_state_t;

typedef struct xrm_pack_info_t {
    char     id[XRM_ID_MAX_LEN];
    char     title[XRM_ID_MAX_LEN];
    uint32_t duration_ms;
    float    nominal_fps;
    uint16_t rec_hz_visionos;
    uint16_t rec_hz_quest;
    uint16_t rec_hz_androidxr;
    uint16_t rec_hz_pico;
    bool     has_lighting;
    bool     has_audio_fp;
    bool     has_haptics;
    uint32_t chunk_count;
    uint32_t preload_asset_count;
} xrm_pack_info_t;

typedef struct xrm_lighting_sample_t {
    uint8_t   zones_top;
    uint8_t   zones_bottom;
    uint8_t   zones_left;
    uint8_t   zones_right;
    uint8_t   total_zones;
    xrm_rgb_t zones[XRM_MAX_LIGHTING_ZONES];
    uint8_t   avg_luma;
    uint8_t   bass_energy;
} xrm_lighting_sample_t;

typedef struct xrm_active_event_t {
    char             id[XRM_ID_MAX_LEN];
    char             asset_id[XRM_ID_MAX_LEN];
    char             effect_name[XRM_ID_MAX_LEN];
    char             spz_uri[XRM_URI_MAX_LEN];    /* v1.1: embedded .spz Gaussian Splat world path for PORTAL_WORLD */
    xrm_event_type_t type;
    xrm_anchor_t     anchor;
    uint32_t         start_ms;
    uint32_t         end_ms;
    float            progress;           /* Normalized 0..1 within event window */
    xrm_vec3_t       world_pos;          /* Resolved world position via room-anchor solver */
    xrm_vec3_t       velocity;           /* v1.1: atmospheric field flow vector (m/s) */
    xrm_rgb_t        color;              /* v1.1: primary tint RGB for particles / projection / portal rim */
    float            density;            /* v1.1: normalized 0..1 particle/effect density */
    float            turbulence;         /* v1.1: normalized 0..1 curl/noise turbulence */
    float            step_inside_scale;  /* v1.1: world scale when viewer activates Step Inside on a .spz portal */
    float            scale;
    float            intensity;
    float            passthrough_opacity;/* Target passthrough opacity [0..1] */
    bool             interaction_active; /* True if viewer hand/gaze trigger fired */
} xrm_active_event_t;

typedef struct xrm_sync_status_t {
    xrm_sync_state_t state;
    double           estimated_pts_ms;
    float            confidence;         /* 0..1 match confidence */
    uint32_t         matched_votes;
} xrm_sync_status_t;

typedef struct xrm_frame_output_t {
    double                pts_ms;
    xrm_sync_state_t      sync_state;
    bool                  has_lighting;
    xrm_lighting_sample_t lighting;
    uint32_t              active_event_count;
    xrm_active_event_t    active_events[XRM_MAX_ACTIVE_EVENTS];
} xrm_frame_output_t;

typedef struct xrm_pack_t   xrm_pack_t;
typedef struct xrm_engine_t xrm_engine_t;

/* Byte-range reader callback for HTTP Range / remote streaming of uncompressed .xrm containers.
 * Returns number of bytes actually read into `dst` (must equal `len` for success). */
typedef size_t (*xrm_read_range_fn)(void* user_data, uint64_t offset, uint8_t* dst, size_t len);
typedef void   (*xrm_stream_close_fn)(void* user_data);

/* Pack loading & inspection (uncompressed ZIP_STORED .xrm container) */
xrm_pack_t* xrm_pack_open_file(const char* path, xrm_error_t* out_err);
xrm_pack_t* xrm_pack_open_memory(const uint8_t* data, size_t size, xrm_error_t* out_err);
xrm_pack_t* xrm_pack_open_stream(uint64_t total_size,
                                 xrm_read_range_fn read_fn,
                                 xrm_stream_close_fn close_fn,
                                 void* user_data,
                                 xrm_error_t* out_err);
void        xrm_pack_close(xrm_pack_t* pack);
xrm_error_t xrm_pack_get_info(const xrm_pack_t* pack, xrm_pack_info_t* out_info);

/* Direct zero-copy (or on-demand range-streamed) access to embedded asset bytes (e.g. .glb, .usdz, .spz) */
xrm_error_t xrm_pack_get_entry(const xrm_pack_t* pack, const char* entry_path,
                               const uint8_t** out_ptr, size_t* out_size);

/* Query the uncompressed byte range [offset, offset+size) of an entry inside the .xrm container */
xrm_error_t xrm_pack_get_entry_range(const xrm_pack_t* pack, const char* entry_path,
                                     uint64_t* out_offset, size_t* out_size);

/* Query asset URIs declared in chunk preload_assets (e.g. .spz worlds & .glb/.usdz props) for async preloading */
const char* xrm_pack_get_preload_uri(const xrm_pack_t* pack, uint32_t index);

/* Runtime playback & sync engine */
xrm_engine_t* xrm_engine_create(const xrm_pack_t* pack);
void          xrm_engine_destroy(xrm_engine_t* eng);

void xrm_engine_set_room(xrm_engine_t* eng, const xrm_room_state_t* room);

/* Helper: compute screen frame from 2-corner pinch calibration (top-left & bottom-right) */
void xrm_screen_from_two_corners(xrm_vec3_t top_left, xrm_vec3_t bottom_right,
                                 xrm_vec3_t viewer_pos, xrm_screen_frame_t* out_screen);

/* Mode A: Direct playback sync (virtual screen Media3 / AVPlayer PTS) */
void xrm_engine_set_direct_pts(xrm_engine_t* eng, double pts_ms, double device_time_ms, bool is_playing);

/* Mode B: Real-TV / projector on-device audio-fingerprint sync (16kHz mono float PCM [-1..1]) */
bool xrm_engine_push_mic_pcm(xrm_engine_t* eng, const float* samples_16khz, size_t sample_count,
                             double device_time_ms, xrm_sync_status_t* out_status);

/* Query current PLL sync state & estimated movie PTS at device_time_ms */
void xrm_engine_get_sync_status(const xrm_engine_t* eng, double device_time_ms,
                                xrm_sync_status_t* out_status);

/* Clear mic buffer and unlock Real-TV audio-fingerprint PLL */
void xrm_engine_reset_sync(xrm_engine_t* eng);

/* Per-VSync frame evaluation (<0.2ms, zero heap allocations) */
void xrm_engine_tick(xrm_engine_t* eng, double device_time_ms, xrm_frame_output_t* out_frame);

/* Offline DSP helper: build binary audio.afp buffer from 16kHz mono PCM */
xrm_error_t xrm_afp_build_to_file(const float* samples_16khz, size_t sample_count,
                                  uint32_t duration_ms, const char* out_afp_path,
                                  uint32_t* out_landmark_count);

#ifdef __cplusplus
}
#endif

#endif /* XRM_H */

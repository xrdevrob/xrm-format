#include "xrm/xrm.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#define CHECK(cond, msg)                                                           \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
            return 1;                                                              \
        }                                                                          \
    } while (0)

int main(int argc, char** argv) {
    const char* xrm_path = (argc >= 2) ? argv[1] : "demo_out/demo.xrm";
    const char* pcm_path = (argc >= 3) ? argv[2] : "demo_out/demo_16khz.f32";

    std::printf("=== Testing libxrmcore on %s ===\n", xrm_path);

    // 1. Open uncompressed .xrm archive
    xrm_error_t err = XRM_OK;
    xrm_pack_t* pack = xrm_pack_open_file(xrm_path, &err);
    CHECK(pack != nullptr && err == XRM_OK, "Failed to open .xrm archive");

    xrm_pack_info_t info{};
    CHECK(xrm_pack_get_info(pack, &info) == XRM_OK, "Failed to read pack info");
    std::printf("Pack loaded: id='%s', title='%s', %.3f fps, %u ms, rec_hz(AVP=%u, Quest=%u)\n",
                info.id, info.title, info.nominal_fps, info.duration_ms,
                info.rec_hz_visionos, info.rec_hz_quest);

    CHECK(info.has_lighting, "Expected lighting.lgt track");
    CHECK(info.has_audio_fp, "Expected audio.afp index");
    CHECK(info.chunk_count >= 1, "Expected at least 1 timeline chunk");
    CHECK(info.rec_hz_visionos == 96 && info.rec_hz_quest == 72, "Expected 24fps cinema cadence hints");

    // 2. Verify zero-copy entry lookup
    const uint8_t* raw_ptr = nullptr;
    size_t raw_size = 0;
    CHECK(xrm_pack_get_entry(pack, "manifest.json", &raw_ptr, &raw_size) == XRM_OK && raw_size > 20,
          "Zero-copy manifest.json lookup failed");

    // 3. Configure room via 2-corner real-TV pinch calibration
    xrm_engine_t* eng = xrm_engine_create(pack);
    CHECK(eng != nullptr, "Failed to create engine");

    xrm_room_state_t room{};
    xrm_screen_from_two_corners(
        {-0.8f, 1.75f, -2.5f}, // top-left corner of a 65" TV on wall
        { 0.8f, 0.85f, -2.5f}, // bottom-right corner
        { 0.0f, 1.25f,  0.0f}, // viewer seated 2.5m away
        &room.screen);
    room.floor_y_m = 0.0f;
    room.ceiling_y_m = 2.6f;
    room.viewer_head_pos = {0.0f, 1.25f, 0.0f};
    room.viewer_head_forward = {0.0f, 0.0f, -1.0f};
    room.viewer_palm_open = true;
    room.viewer_palm_pos = {0.05f, 1.22f, -1.4f}; // Hand reached out toward hero prop
    xrm_engine_set_room(eng, &room);

    CHECK(std::fabs(room.screen.width_m - 1.6f) < 1e-3f, "TV width calibration mismatch");
    CHECK(std::fabs(room.screen.height_m - 0.9f) < 1e-3f, "TV height calibration mismatch");
    CHECK(room.screen.normal.z > 0.99f, "TV normal should face viewer (+Z)");

    // 4. Test Mode A: Direct virtual-screen playback & Ambilight color transitions
    xrm_frame_output_t frame{};

    // Chapter 1 (t = 2.5s): Red/Orange dominant + wall shockwave event active
    xrm_engine_set_direct_pts(eng, 2500.0, 1000.0, true);
    xrm_engine_tick(eng, 1000.0, &frame);
    CHECK(frame.has_lighting && frame.lighting.total_zones == 26, "Expected 26 Ambilight zones");
    std::printf("t=2.5s Ambilight zone[0] RGB=(%u,%u,%u) bass=%u active_events=%u\n",
                frame.lighting.zones[0].r, frame.lighting.zones[0].g, frame.lighting.zones[0].b,
                frame.lighting.bass_energy, frame.active_event_count);
    CHECK(frame.lighting.zones[0].r > 180 && frame.lighting.zones[0].b < 80, "Chapter 1 should be red/orange");
    CHECK(frame.active_event_count >= 1, "Expected wall shockwave event at t=2.5s");

    // Chapter 2 (t = 7.5s): Deep Cyan underwater + hero breakout + palm interaction active
    xrm_engine_set_direct_pts(eng, 7500.0, 6000.0, true);
    xrm_engine_tick(eng, 6000.0, &frame);
    std::printf("t=7.5s Ambilight zone[0] RGB=(%u,%u,%u) active_events=%u\n",
                frame.lighting.zones[0].r, frame.lighting.zones[0].g, frame.lighting.zones[0].b,
                frame.active_event_count);
    CHECK(frame.lighting.zones[0].b > 180 && frame.lighting.zones[0].r < 80, "Chapter 2 should be cyan/blue");
    bool saw_palm_trigger = false;
    for (uint32_t i = 0; i < frame.active_event_count; ++i) {
        if (std::strcmp(frame.active_events[i].id, "evt_hero_breakout") == 0) {
            saw_palm_trigger = frame.active_events[i].interaction_active;
        }
    }
    CHECK(saw_palm_trigger, "Expected viewer_palm_open trigger to fire on evt_hero_breakout");

    // 5. Test Mode B: Real-TV on-device audio-fingerprint sync with simulated living-room noise!
    std::ifstream pcm_ifs(pcm_path, std::ios::binary | std::ios::ate);
    CHECK(pcm_ifs.good(), "Failed to open exported 16kHz PCM for real-TV sync test");
    const size_t total_samples = static_cast<size_t>(pcm_ifs.tellg()) / sizeof(float);
    pcm_ifs.seekg(0, std::ios::beg);
    std::vector<float> movie_pcm(total_samples);
    pcm_ifs.read(reinterpret_cast<char*>(movie_pcm.data()),
                 static_cast<std::streamsize>(total_samples * sizeof(float)));

    // Create a fresh engine with ZERO knowledge of playback time
    xrm_engine_t* tv_eng = xrm_engine_create(pack);
    xrm_engine_set_room(tv_eng, &room);

    // Take a 3.0-second slice starting at true movie time = 6,250 ms and add simulated room noise
    const double true_start_ms = 6250.0;
    const size_t slice_start = static_cast<size_t>(true_start_ms * 16.0);
    const size_t slice_len   = 16000 * 3; // 3 seconds
    CHECK(slice_start + slice_len <= movie_pcm.size(), "Test audio slice out of range");

    std::mt19937 rng(42);
    std::normal_distribution<float> room_noise(0.0f, 0.025f);
    std::vector<float> noisy_mic(slice_len);
    for (size_t i = 0; i < slice_len; ++i) {
        noisy_mic[i] = movie_pcm[slice_start + i] * 0.75f + room_noise(rng);
    }

    // Feed audio in realistic 500ms mic chunks
    xrm_sync_status_t sync{};
    double dev_clock_ms = 10000.0;
    const size_t chunk_samples = 8000; // 500ms at 16kHz
    bool locked = false;
    for (size_t off = 0; off < slice_len; off += chunk_samples) {
        dev_clock_ms += 500.0;
        if (xrm_engine_push_mic_pcm(tv_eng, noisy_mic.data() + off, chunk_samples, dev_clock_ms, &sync)) {
            locked = true;
        }
    }

    const double expected_end_pts_ms = true_start_ms + 3000.0; // 9,250 ms
    const double sync_err_ms = std::fabs(sync.estimated_pts_ms - expected_end_pts_ms);
    std::printf("Real-TV noisy mic sync: state=%d, estimated=%.1f ms, true=%.1f ms, error=%.1f ms (votes=%u, conf=%.2f)\n",
                static_cast<int>(sync.state), sync.estimated_pts_ms, expected_end_pts_ms,
                sync_err_ms, sync.matched_votes, sync.confidence);

    CHECK(locked && sync.state == XRM_SYNC_LOCKED, "Audio-fingerprint engine failed to lock onto noisy TV audio");
    CHECK(sync_err_ms < 75.0, "Audio-fingerprint sync error exceeded 75ms tolerance");

    // Test silence hysteresis (200ms brief dip stays LOCKED; 500ms silence pauses)
    std::vector<float> short_silence(3200, 0.0f); // 200ms
    dev_clock_ms += 200.0;
    xrm_engine_push_mic_pcm(tv_eng, short_silence.data(), short_silence.size(), dev_clock_ms, &sync);
    CHECK(sync.state == XRM_SYNC_LOCKED, "Brief 200ms dialogue dip should keep real-TV sync LOCKED");

    std::vector<float> silence(8000, 0.0f); // 500ms
    dev_clock_ms += 500.0;
    xrm_engine_push_mic_pcm(tv_eng, silence.data(), silence.size(), dev_clock_ms, &sync);
    CHECK(sync.state == XRM_SYNC_PAUSED, "Expected sustained silence to transition real-TV sync to PAUSED");

    // Verify sync status query & reset
    xrm_sync_status_t queried{};
    xrm_engine_get_sync_status(tv_eng, dev_clock_ms + 100.0, &queried);
    CHECK(queried.state == XRM_SYNC_PAUSED, "Expected get_sync_status to report PAUSED");
    xrm_engine_reset_sync(tv_eng);
    xrm_engine_get_sync_status(tv_eng, dev_clock_ms + 200.0, &queried);
    CHECK(queried.state == XRM_SYNC_UNLOCKED, "Expected reset_sync to transition to UNLOCKED");

    // 6. Test byte-range streaming backend (xrm_pack_open_stream) simulating HTTP Range requests
    {
        std::ifstream raw_ifs(xrm_path, std::ios::binary | std::ios::ate);
        CHECK(raw_ifs.good(), "Failed to open .xrm for byte-range stream test");
        const size_t file_sz = static_cast<size_t>(raw_ifs.tellg());
        raw_ifs.seekg(0, std::ios::beg);
        struct MemRangeCtx {
            std::vector<uint8_t> bytes;
            size_t range_calls = 0;
            size_t bytes_fetched = 0;
        };
        auto* ctx = new MemRangeCtx();
        ctx->bytes.resize(file_sz);
        raw_ifs.read(reinterpret_cast<char*>(ctx->bytes.data()), static_cast<std::streamsize>(file_sz));

        auto range_read = [](void* ud, uint64_t off, uint8_t* dst, size_t len) -> size_t {
            auto* c = static_cast<MemRangeCtx*>(ud);
            if (off >= c->bytes.size()) return 0;
            const size_t avail = std::min(len, c->bytes.size() - static_cast<size_t>(off));
            std::memcpy(dst, c->bytes.data() + off, avail);
            ++c->range_calls;
            c->bytes_fetched += avail;
            return avail;
        };
        auto range_close = [](void* ud) { delete static_cast<MemRangeCtx*>(ud); };

        xrm_error_t serr = XRM_OK;
        xrm_pack_t* spack = xrm_pack_open_stream(file_sz, range_read, range_close, ctx, &serr);
        CHECK(spack != nullptr && serr == XRM_OK, "xrm_pack_open_stream failed");

        xrm_pack_info_t sinfo{};
        CHECK(xrm_pack_get_info(spack, &sinfo) == XRM_OK, "stream pack info failed");
        CHECK(std::strcmp(sinfo.id, info.id) == 0 && sinfo.chunk_count == info.chunk_count,
              "stream pack info mismatch");

        uint64_t m_off = 0;
        size_t m_sz = 0;
        CHECK(xrm_pack_get_entry_range(spack, "manifest.json", &m_off, &m_sz) == XRM_OK && m_sz == raw_size,
              "stream get_entry_range mismatch");

        const uint8_t* s_ptr = nullptr;
        size_t s_sz = 0;
        CHECK(xrm_pack_get_entry(spack, "manifest.json", &s_ptr, &s_sz) == XRM_OK &&
              s_sz == raw_size && std::memcmp(s_ptr, raw_ptr, raw_size) == 0,
              "stream manifest.json bytes mismatch");
        std::printf("Byte-range stream test: %zu range calls, %zu bytes fetched (file=%zu bytes)\n",
                    ctx->range_calls, ctx->bytes_fetched, file_sz);
        xrm_pack_close(spack);
    }

    xrm_engine_destroy(tv_eng);
    xrm_engine_destroy(eng);
    xrm_pack_close(pack);

    std::printf("ALL libxrmcore TESTS PASSED!\n");
    return 0;
}

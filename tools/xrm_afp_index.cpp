#include "xrm/xrm.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "Usage: xrm-afp-index <in_f32le_16khz.pcm> <duration_ms> <out.afp>\n");
        return 1;
    }

    const char* in_path  = argv[1];
    const uint32_t dur_ms = static_cast<uint32_t>(std::strtoul(argv[2], nullptr, 10));
    const char* out_path = argv[3];

    std::ifstream ifs(in_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        std::fprintf(stderr, "Error: failed to open PCM file: %s\n", in_path);
        return 2;
    }
    const auto byte_size = ifs.tellg();
    if (byte_size < 4096) {
        std::fprintf(stderr, "Error: PCM input too short (%lld bytes)\n", static_cast<long long>(byte_size));
        return 3;
    }
    ifs.seekg(0, std::ios::beg);

    const size_t sample_count = static_cast<size_t>(byte_size) / sizeof(float);
    std::vector<float> samples(sample_count);
    if (!ifs.read(reinterpret_cast<char*>(samples.data()), static_cast<std::streamsize>(sample_count * sizeof(float)))) {
        std::fprintf(stderr, "Error: failed reading PCM data\n");
        return 4;
    }

    uint32_t landmarks = 0;
    const xrm_error_t err = xrm_afp_build_to_file(samples.data(), samples.size(), dur_ms, out_path, &landmarks);
    if (err != XRM_OK) {
        std::fprintf(stderr, "Error: xrm_afp_build_to_file failed (%d)\n", static_cast<int>(err));
        return 5;
    }

    std::printf("Indexed %u acoustic landmarks -> %s\n", landmarks, out_path);
    return 0;
}

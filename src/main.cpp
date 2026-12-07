/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"
#include "instrument/lv2_host.h"
#include "wav_export.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--export-wav") == 0) {
        if (model::export_pattern_wav(argv[2])) return 0;
        std::fprintf(stderr, "Could not write WAV to %s\n", argv[2]);
        return 1;
    }
    if (argc == 3 && std::strcmp(argv[1], "--lv2-probe") == 0) {
        std::string error;
        if (instrument::make_lv2(argv[2], error)) return 0;
        std::fprintf(stderr, "LV2 load probe: %s\n", error.c_str());
        return 1;
    }
    if (argc == 5 && std::strcmp(argv[1], "--lv2-isolated") == 0)
        return instrument::run_lv2_isolated(argv[2], std::atoi(argv[3]), argv[4]);
    instrument::enable_lv2_probe();
    const bool reference_size = argc == 2 && std::strcmp(argv[1], "--editor-240") == 0;
    if (argc != 1 && !reference_size) {
        std::fprintf(stderr, "Usage: zeroacid [--editor-240 | --export-wav FILE]\n");
        return 2;
    }

    app::Application application;
    return application.run(reference_size);
}

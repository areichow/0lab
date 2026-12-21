/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"
#include "audio_residency.h"
#include "instrument/lv2_host.h"

#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    if (const int result = instrument::run_lv2_helper(argc, argv); result >= 0) return result;
    instrument::enable_lv2_probe();
    const bool reference_size = argc == 2 && std::strcmp(argv[1], "--editor-240") == 0;
    if (argc != 1 && !reference_size) {
        std::fprintf(stderr, "Usage: 0lab [--editor-240]\n");
        return 2;
    }

#if !USE_DESKTOP
    platform::AudioResidency residency;
    residency.prepare_launch();
#endif
    app::Application application;
    return application.run(reference_size);
}

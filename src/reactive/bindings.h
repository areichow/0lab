/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "subjects.h"

#include "lvgl.h"

namespace reactive {

enum class ThemeRole {
    Screen,
    Surface,
    Bar,
    Button,
    Text,
};

void bind_theme(lv_obj_t* obj, lv_subject_t* dark_mode_subject, ThemeRole role);
void bind_theme(lv_obj_t* obj, Subject& dark_mode_subject, ThemeRole role);

} // namespace reactive

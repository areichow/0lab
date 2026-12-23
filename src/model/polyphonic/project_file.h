#ifndef AMY_PROJECT_FILE_H
#define AMY_PROJECT_FILE_H
#include "project.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

bool lab_read_track_settings(FILE*, LabProject*);
bool lab_write_track_settings(FILE*, const LabProject*);
bool lab_file_name(const char *);

#ifdef __cplusplus
}
#endif
#endif

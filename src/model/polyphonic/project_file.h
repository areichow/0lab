#ifndef AMY_PROJECT_FILE_H
#define AMY_PROJECT_FILE_H
#include "project.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

const char *poly_file_load(const char *directory, const char *name, LabProject *);
const char *poly_file_save(const char *directory, const char *name, const LabProject *, bool replace);

bool lab_read_track_settings(FILE*, LabProject*);
bool lab_write_track_settings(FILE*, const LabProject*);
bool lab_file_name(const char *);
const char *lab_file_load(const char *directory, const char *name, LabProject *);
const char *lab_file_save(const char *directory, const char *name, const LabProject *, bool replace);
#ifdef __cplusplus
}
#endif
#endif

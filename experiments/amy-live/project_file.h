#ifndef AMY_PROJECT_FILE_H
#define AMY_PROJECT_FILE_H
#include "project.h"

bool lab_file_name(const char *);
const char *lab_file_load(const char *directory, const char *name, LabProject *);
const char *lab_file_save(const char *directory, const char *name, const LabProject *, bool replace);
#endif

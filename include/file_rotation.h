#pragma once
#include <stdio.h>

#ifdef DSD_FILE_ROTATION
#ifdef __cplusplus
extern "C" {
#endif
void rotation_start(const char *lrrp, const char *events);
FILE *rotation_open(const char *path, const char *mode);
int rotation_close(FILE *file);
#ifdef __cplusplus
}
#endif
#else
#define rotation_start(lrrp, events) ((void)0)
#define rotation_open fopen
#define rotation_close fclose
#endif

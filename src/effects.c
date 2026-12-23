#include "effects.h"
#include "config.h"
#include "fileio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <cjson/cJSON.h>

int effect_request(const char *name, const char *effect, int on) {
    char path[256], body[64];
    mkdir(EFFECTS_DIR, 0755);
    snprintf(path, sizeof(path), "%s/%s.json", EFFECTS_DIR, name);
    snprintf(body, sizeof(body), "{\"%s\":%s}\n", effect, on ? "true" : "false");
    return write_atomic(path, body);
}

int effect_wanted(const char *effect) {
    DIR *d = opendir(EFFECTS_DIR);
    if (!d) return 0;
    int want = 0;
    struct dirent *e;
    while (!want && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 6 || strcmp(e->d_name + l - 5, ".json") != 0) continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", EFFECTS_DIR, e->d_name);
        char *raw = read_file(path);
        cJSON *root = raw ? cJSON_Parse(raw) : NULL;
        free(raw);
        if (cJSON_IsTrue(cJSON_GetObjectItem(root, effect))) want = 1;
        cJSON_Delete(root);
    }
    closedir(d);
    return want;
}

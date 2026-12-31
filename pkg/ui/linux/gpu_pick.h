// Which Vulkan driver the loader has to open, told by the kernel driver of the GPU.
#ifndef UI_GPU_PICK_H
#define UI_GPU_PICK_H

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <unistd.h>

// A VK_LOADER_DRIVERS_SELECT pattern over the manifest names, or nothing for a GPU not known here.
static inline const char *ui_gpu_loader_pattern(const char *driver) {
    static const char *const table[][2] = {
        { "nvidia", "*nvidia*" }, { "nouveau", "*nouveau*" },
        { "amdgpu", "*radeon*,*amd*" }, { "radeon", "*radeon*,*amd*" },
        { "i915", "*intel*" }, { "xe", "*intel*" }, { "asahi", "*asahi*" }, { "msm", "*freedreno*" },
        { "panfrost", "*panfrost*" }, { "panthor", "*panfrost*" }, { "v3d", "*broadcom*" }, { "vc4", "*broadcom*" },
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) if (strcmp(driver, table[i][0]) == 0) return table[i][1];
    return NULL;
}

static inline int ui_gpu_link_name(const char *path, char *out, size_t cap) {
    char target[512];
    ssize_t n = readlink(path, target, sizeof(target) - 1);
    if (n <= 0) return 0;
    target[n] = '\0';
    const char *slash = strrchr(target, '/');
    int len = snprintf(out, cap, "%s", slash ? slash + 1 : target);
    return len > 0 && (size_t)len < cap;
}

// The kernel driver of `device`, the one the compositor draws with. Without that knowledge, the
// driver every GPU in the machine shares. `sys` is where sysfs is mounted.
static inline int ui_gpu_driver_of(const char *sys, uint64_t device, char *out, size_t cap) {
    char path[512];
    if (device != 0) {
        snprintf(path, sizeof(path), "%s/dev/char/%u:%u/device/driver", sys, major((dev_t)device), minor((dev_t)device));
        return ui_gpu_link_name(path, out, cap);
    }
    snprintf(path, sizeof(path), "%s/class/drm", sys);
    DIR *dir = opendir(path);
    if (!dir) return 0;
    int found = 0;
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (strncmp(e->d_name, "renderD", 7) != 0) continue;
        char name[64];
        snprintf(path, sizeof(path), "%s/class/drm/%s/device/driver", sys, e->d_name);
        if (!ui_gpu_link_name(path, name, sizeof(name)) || (found && strcmp(name, out) != 0)) { found = 0; break; }
        found = snprintf(out, cap, "%s", name) < (int)cap;
    }
    closedir(dir);
    return found;
}

#endif

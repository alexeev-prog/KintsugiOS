#ifndef SYSABI_H
#define SYSABI_H

#define KOS_PROC_UNUSED 0u
#define KOS_PROC_READY 1u
#define KOS_PROC_RUNNING 2u
#define KOS_PROC_WAITING 3u
#define KOS_PROC_ZOMBIE 4u

static inline const char* kos_state_name(unsigned int state) {
    switch (state) {
        case KOS_PROC_READY:
            return "ready";
        case KOS_PROC_RUNNING:
            return "run";
        case KOS_PROC_WAITING:
            return "wait";
        case KOS_PROC_ZOMBIE:
            return "zombie";
        default:
            return "-";
    }
}

/* Fixed-width shared read-only diagnostic ABI. Kernel and apps must be rebuilt together. */
typedef struct {
    unsigned int pid, parent, state, ticks, heap_bytes;
    unsigned int group;
    unsigned int uid, gid;
    unsigned int open_fds;
    char name[32];
} kos_process_info;

typedef struct {
    unsigned int mounted, sectors, cluster_bytes, clusters, free_clusters;
    unsigned int disk_sectors;
    char model[41];
    char fs[8];
} kos_disk_info;
#endif

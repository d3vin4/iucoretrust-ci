/* Dump CoreTrust from this process's own address space.
 *
 * Runs as our (legitimately signed) test app on the target device.
 * dlopen()s the private framework, finds its mach_header among the
 * loaded images, then copies every file-backed segment into a buffer
 * and writes it to $TMPDIR/ct.bin, where the host retrieves it through
 * the developer file service.
 *
 * Built without an SDK: libSystem symbols are declared here and
 * resolved at runtime (-undefined dynamic_lookup).
 */

typedef unsigned long size_t;
typedef unsigned long long u64;
typedef unsigned int u32;

extern void *dlopen(const char *, int);
extern void *dyld_get_image_header(unsigned int);
extern const char *dyld_get_image_name(unsigned int);
extern unsigned int dyld_image_count(void);
extern char *getenv(const char *);
extern int open(const char *, int, ...);
extern long write(int, const void *, size_t);
extern int close(int);
extern char *strstr(const char *, const char *);
extern char *strcpy(char *, const char *);
extern char *strcat(char *, const char *);
extern void *memcpy(void *, const void *, size_t);
extern int UIApplicationMain(int, char **, void *, void *);

#define RTLD_NOW 2
#define O_WRONLY 1
#define O_CREAT 0x200
#define O_TRUNC 0x400
#define LC_SEGMENT_64 0x19

struct mach_header_64 {
    u32 magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved;
};

struct load_command {
    u32 cmd, cmdsize;
};

struct segment_command_64 {
    u32 cmd, cmdsize;
    char segname[16];
    u64 vmaddr, vmsize, fileoff, filesize;
    u32 maxprot, initprot, nsects, flags;
};

static char out[16 * 1024 * 1024];

#ifndef CONTAINER
#define CONTAINER ""
#endif

static int write_file(const char *path, const void *buf, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return -1;
    write(fd, buf, len);
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    {
        char marker[512];
        strcpy(marker, CONTAINER);
        strcat(marker, "/Documents/ran.marker");
        write_file(marker, "ran\n", 4);
    }
    dlopen("/System/Library/PrivateFrameworks/CoreTrust.framework/CoreTrust", RTLD_NOW);
    unsigned int n = dyld_image_count();
    struct mach_header_64 *hdr = 0;
    for (unsigned int i = 0; i < n; i++) {
        const char *name = dyld_get_image_name(i);
        if (name && strstr(name, "CoreTrust")) {
            hdr = (struct mach_header_64 *)dyld_get_image_header(i);
            break;
        }
    }
    if (!hdr)
        return 2;
    char *p = (char *)hdr + sizeof(struct mach_header_64);
    u64 text_vmaddr = 0;
    u64 max_end = 0;
    for (u32 i = 0; i < hdr->ncmds; i++) {
        struct load_command *lc = (struct load_command *)p;
        if (lc->cmd == LC_SEGMENT_64) {
            struct segment_command_64 *seg = (struct segment_command_64 *)lc;
            if (text_vmaddr == 0)
                text_vmaddr = seg->vmaddr;
            if (seg->filesize && seg->fileoff + seg->filesize > max_end)
                max_end = seg->fileoff + seg->filesize;
        }
        p += lc->cmdsize;
    }
    if (max_end == 0 || max_end > sizeof(out))
        return 3;
    p = (char *)hdr + sizeof(struct mach_header_64);
    for (u32 i = 0; i < hdr->ncmds; i++) {
        struct load_command *lc = (struct load_command *)p;
        if (lc->cmd == LC_SEGMENT_64) {
            struct segment_command_64 *seg = (struct segment_command_64 *)lc;
            if (seg->filesize)
                memcpy(out + seg->fileoff,
                       (char *)hdr + (seg->vmaddr - text_vmaddr),
                       seg->filesize);
        }
        p += lc->cmdsize;
    }
    const char *dirs[4] = {CONTAINER, getenv("TMPDIR"), getenv("HOME"), "."};
    const char *names[4] = {"/Documents/ct.bin", "/ct.bin",
                           "/Documents/ct.bin", "/ct.bin"};
    int wrote = -1;
    for (int i = 0; i < 4; i++) {
        if (!dirs[i] || !dirs[i][0])
            continue;
        char path[512];
        strcpy(path, dirs[i]);
        strcat(path, names[i]);
        if (write_file(path, out, max_end) < 0)
            continue;
        wrote = i;
        char status[512];
        strcpy(status, dirs[i]);
        strcat(status, "/ct.status");
        int sfd = open(status, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (sfd >= 0) {
            char marker[2] = {'0' + i, '\n'};
            write(sfd, marker, 2);
            close(sfd);
        }
        break;
    }
    /* stay alive as a normal UI app so FrontBoard keeps us registered */
    return UIApplicationMain(argc, argv, 0, 0);
}

#define _GNU_SOURCE
#include "tapelib.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/mtio.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "logger.h"
#include "stopwatch_utils.h"

int drive_init(Drive *drive, const char *device_path) {
    struct mtget info;

    memset(drive, 0, sizeof(*drive));
    drive->fd = open(device_path, O_RDWR | O_CLOEXEC);
    if (drive->fd < 0) {
        log_perror();
        return -1;
    }

    if (ioctl(drive->fd, MTIOCGET, &info) < 0) {
        log_perror();
        close(drive->fd);
        drive->fd = -1;
        return -1;
    }
    drive->block_size =
        (size_t)((info.mt_dsreg & MT_ST_BLKSIZE_MASK) >> MT_ST_BLKSIZE_SHIFT);

    log_trace("Drive %s init, block size is %zu", device_path,
              drive->block_size);

    return 0;
}

void drive_deinit(Drive *drive) {
    if (drive != NULL && drive->fd >= 0) {
        close(drive->fd);
        drive->fd = -1;
    }
}

int drive_rewind(Drive *drive) {
    struct mtop op = {.mt_op = MTREW};
    stopwatch_snapshot();
    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }
    stopwatch_snapshot();
    log_info("Rewound tape in %.0f ms", elapsed_io_ms(get_last_lap()));
    return 0;
}

int drive_ensure_logical_block(Drive *drive) {
    struct mtop op = {
        .mt_op = MTSETDRVBUFFER,
        .mt_count = MT_ST_BOOLEANS | MT_ST_SCSI2LOGICAL,
    };

    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }

    return 0;
}

int drive_ensure_sync_writes(Drive *drive) {
    struct mtop op = {
        .mt_op = MTSETDRVBUFFER,
        .mt_count =
            MT_ST_CLEARBOOLEANS | MT_ST_BUFFER_WRITES | MT_ST_ASYNC_WRITES,
    };

    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }

    return 0;
}

int drive_ensure_no_read_ahead(Drive *drive) {
    struct mtop op = {
        .mt_op = MTSETDRVBUFFER,
        .mt_count =
            MT_ST_CLEARBOOLEANS | MT_ST_READ_AHEAD,
    };

    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }

    return 0;
}

int drive_set_compression(Drive *drive, bool value) {
    struct mtop op = {
        .mt_op = MTCOMPRESSION,
        .mt_count = value,
    };

    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }

    return 0;
}

int drive_seek(Drive *drive, int block) {
    if (block == 0) {
        return drive_rewind(drive);
    }
    struct mtop op = {.mt_op = MTSEEK, .mt_count = block};
    stopwatch_snapshot();
    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }
    stopwatch_snapshot();
    log_info("Seeked in %.0f ms", elapsed_io_ms(get_last_lap()));
    return 0;
}

int drive_tell(const Drive *drive) {
    struct mtpos pos;
    if (ioctl(drive->fd, MTIOCPOS, &pos) < 0) {
        log_perror();
        return -1;
    }
    return pos.mt_blkno;
}

int drive_set_block_size(Drive *drive, int block_size) {
    struct mtop op = {.mt_op = MTSETBLK, .mt_count = block_size};
    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }
    drive->block_size = block_size;
    return 0;
}

int drive_write_filemark(Drive *drive, int count) {
    struct mtop op = {
        .mt_op = MTWEOF,
        .mt_count = count,
    };
    if (ioctl(drive->fd, MTIOCTOP, &op) < 0) {
        log_perror();
        return -1;
    }
    return 0;
}

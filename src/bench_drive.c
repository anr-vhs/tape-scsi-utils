#include "bench.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "logger.h"
#include "stopwatch_utils.h"
#include "tapelib.h"

#define KB *1024
#define MB *1024 KB
#define GB *1024 MB
#define TB *1024 GB

static const size_t BLOCK_SIZE = 512 KB;
static const size_t IO_SIZE = 2 * 1024 * BLOCK_SIZE;

int setup_drive(Drive *drive) {
    if (drive_ensure_logical_block(drive)) {
        return -1;
    }
    if (drive_ensure_sync_writes(drive)) {
        return -1;
    }
    if (drive_ensure_no_read_ahead(drive)) {
        return -1;
    }
    if (drive_set_compression(drive, false)) {
        return -1;
    }

    log_debug("Successfully setup drive");

    return 0;
}

static long benchmark_writes(Drive *drive, FILE *output_file) {
    drive_rewind(drive);

    char *data = calloc(IO_SIZE, 1);
    memset(data, 'A', IO_SIZE);

    size_t current_block = drive_tell(drive);
    size_t previous_block;

    ssize_t written;
    do {
        previous_block = current_block;

        stopwatch_snapshot();
        written = write(drive->fd, data, IO_SIZE);
        stopwatch_snapshot();

        if (written == -1) {
            log_perror();
            free(data);
            if (errno == ENOSPC) {
                // We have hit the early warning, we can keep writting a few MB
                // so let's write the end of data and return
                drive_write_filemark(drive, 2);
                return current_block;
            }
            return -1;
        }

        log_trace("Wrote %.3lf GB", (double)written / (double)(1l GB));

        current_block = drive_tell(drive);

        log_trace("Total written: %zu GB",
                  (current_block * BLOCK_SIZE) / (1l GB));

        fprintf(output_file, "%zu,%zu,%.2f\n", previous_block, current_block,
                elapsed_io_ms(get_last_lap()));
    } while (written == IO_SIZE);

    free(data);
    return current_block;
}

static long benchmark_reads_all_tape(Drive *drive, FILE *output_file) {
    drive_rewind(drive);

    char *data = calloc(IO_SIZE, 1);

    size_t current_block = drive_tell(drive);
    size_t previous_block;

    ssize_t bytes_read;
    do {
        previous_block = current_block;

        stopwatch_snapshot();
        bytes_read = read(drive->fd, data, IO_SIZE);
        stopwatch_snapshot();

        if (bytes_read == -1) {
            log_perror();
            free(data);
            return -1;
        }

        if (bytes_read == 0) {
            // We probably hit the end of data
            free(data);
            return current_block;
        }

        log_trace("Read %.3lf GB", (double)bytes_read / (double)(1l GB));

        current_block = drive_tell(drive);

        log_trace("Total read: %zu GB", (current_block * BLOCK_SIZE) / (1l GB));

        fprintf(output_file, "%zu,%zu,%.2f\n", previous_block, current_block,
                elapsed_io_ms(get_last_lap()));
    } while (bytes_read == IO_SIZE);

    free(data);
    return current_block;
}

static int force_seek(Drive *drive, int block) {
    char data[BLOCK_SIZE];
    drive_seek(drive, block);
    return read(drive->fd, data, BLOCK_SIZE) != BLOCK_SIZE;
}

static long benchmark_seeks(Drive *drive, FILE *seek_file) {
    drive_rewind(drive);

    return 0;
}

static int benchmark_reads(Drive *drive, FILE *output_file) {
    char *data = malloc(IO_SIZE);
    force_seek(drive, 10029056);

    size_t increment_size = BLOCK_SIZE * 2;

    for (size_t data_size = increment_size; data_size <= IO_SIZE;
         data_size += increment_size) {
        stopwatch_snapshot();
        int bytes_read = read(drive->fd, data, data_size);
        stopwatch_snapshot();

        if (bytes_read != data_size) {
            log_perror();
            free(data);
            return -1;
        }

        log_trace("Read %.3lf MB", (double)data_size / (double)(1l MB));
        fprintf(output_file, "%zu,%.2f\n", data_size,
                elapsed_io_ms(get_last_lap()));
    }

    free(data);

    return 0;
}

int benchmark_drive(Drive *drive) {
    log_debug("Setting up folder");
    if (mkdir("drvbench", 0755) < 0 && errno != EEXIST) {
        log_perror();
        return -1;
    }
    FILE *meta_file = fopen("drvbench/meta.toml", "w");
    FILE *write_file = fopen("drvbench/write.csv", "w");
    FILE *read_file = fopen("drvbench/read.csv", "w");
    FILE *read_size_file = fopen("drvbench/read_size.csv", "w");
    FILE *seek_file = fopen("drvbench/seek.csv", "w");
    if (!meta_file || !write_file) {
        log_perror();
        if (meta_file) {
            fclose(meta_file);
        }
        if (write_file) {
            fclose(write_file);
        }
        return -1;
    }

    log_info("Benchmarking writes");
    setup_drive(drive);

    drive_set_block_size(drive, BLOCK_SIZE);

    long blocks_written = benchmark_writes(drive, write_file);
    if (blocks_written == -1) {
        return -1;
    }

    long blocks_read = benchmark_reads_all_tape(drive, read_file);
    if (blocks_read == -1) {
        return -1;
    }

    if (blocks_written != blocks_read) {
        log_warn("Amount of blocks written and read don't match (%zu != %zu)",
                 blocks_written, blocks_read);
    }

    if (benchmark_reads(drive, read_size_file)) {
        return -1;
    }

    fprintf(meta_file, "block_size = %zu\n", BLOCK_SIZE);
    fprintf(meta_file, "writes_size = %zu\n", IO_SIZE);
    fprintf(meta_file, "total_size_tb = %zu\n",
            ((size_t)blocks_read * BLOCK_SIZE) / (1l TB));

    fclose(meta_file);
    fclose(write_file);
    fclose(read_file);
    fclose(read_size_file);
    fclose(seek_file);

    log_info("Done benchmarking drive");

    return 0;
}

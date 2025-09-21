
#ifndef RAID_H
#define RAID_H

#include "types.h"

// Location of the last block on the disk
// Used to store raid config information
#ifndef DISK_SIZE_BYTES
#define DISK_SIZE_BYTES (1024 * 1024) // 1MB default
#endif

#define VIRTIO_RAID_DISK_SIZE (DISK_SIZE_BYTES)
#define CONFIG_BLOCK_LOCATION ((VIRTIO_RAID_DISK_SIZE / BSIZE) - 1)
#define BLOCKS_PER_DISK       (VIRTIO_RAID_DISK_SIZE / BSIZE)

enum RAID_TYPE {RAID0, RAID1, RAID01, RAID4, RAID5 };
enum DISK_STATUS {FAILED, OK};

// RAID Implementations
int init_raid(enum RAID_TYPE raid);
int read_raid(int blkn, uchar* data);
int write_raid(int blkn, uchar* data);
int disk_fail_raid(int diskn);
int disk_repaired_raid(int diskn);
int info_raid(uint *blkn, uint *blks, uint *diskn);
int destroy_raid();

#endif //RAID_H

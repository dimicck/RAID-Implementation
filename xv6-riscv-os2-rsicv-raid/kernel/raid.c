#include "raid.h"
#include "fs.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"

#define XOR_BLOCKS(dst, src) \
    for (int j = 0; j < (BSIZE); ++j) (dst)[j] ^= (src)[j];

#define CALC_PARITY(parity, src1, src2) \
    for (int j = 0; j < BSIZE; ++j) \
    (parity)[j] ^= (src1)[j] ^ (src2)[j];


struct raid_lock {
    struct spinlock lock;
    int readers;
    int writers;
};

struct RAID {
    enum RAID_TYPE type;
    uint num_disks;
    uint num_blocks;    // total usable blocks across raid
    uint initialized;
    enum DISK_STATUS status[VIRTIO_RAID_DISK_END + 1];
    struct raid_lock lock;
};

static struct RAID raid_data;

// Avoid stack allocation for large arrayss
// Safe reuse without multiple allocations
static uchar buffer_tmp1[BSIZE];
static uchar buffer_tmp2[BSIZE];

void copy_disk(int from, int to);
int more_than_one_failed();
// Helper function for data recovery (RAID4 and RAID5)
int recover_data(int disk, int block, uchar* data);
int write_with_parity(int disk, int block, int parity, uchar* data);
int read_with_parity(const int disk, const int block, uchar* data);

void raid_lock_init() {
	struct raid_lock* lock = &raid_data.lock;
    initlock(&lock->lock, "raid_lock");
    lock->readers = 0;
    lock->writers = 0;
}

void raid_lock_acquire_read() {
  	struct raid_lock* lock = &raid_data.lock;
    acquire(&lock->lock);
    while (lock->writers > 0)  sleep(lock, &lock->lock);
    lock->readers++;
    release(&lock->lock);
}

void raid_lock_acquire_write() {
  	struct raid_lock* lock = &raid_data.lock;
    acquire(&lock->lock);
    while (lock->writers > 0 || lock->readers > 0) sleep(lock, &lock->lock);
    lock->writers++;
    release(&lock->lock);
}

void raid_lock_release_read() {
  	struct raid_lock* lock = &raid_data.lock;
    acquire(&lock->lock);
    if (--lock->readers == 0) wakeup(lock);
    release(&lock->lock);
}

void raid_lock_release_write() {
  	struct raid_lock* lock = &raid_data.lock;
    acquire(&lock->lock);
    lock->writers--;
    wakeup(lock);
    release(&lock->lock);
}

int init_raid(const enum RAID_TYPE raid) {

    // Check if raid structure is already defined
    if (raid_data.initialized) return -1;

    raid_data.type = raid;
    raid_data.initialized = 1;
    raid_data.num_disks = VIRTIO_RAID_DISK_END;

    // Initialize disks statuses in the metadata
    for (int i = 1; i <= raid_data.num_disks; ++i) raid_data.status[i] = OK;

    // Set number of blocks that can be used for storing data, based on the raid type
    switch (raid) {
        case RAID0:
            raid_data.num_blocks = raid_data.num_disks * BLOCKS_PER_DISK;
            break;
        case RAID1:
        case RAID01:
            raid_data.num_blocks = (raid_data.num_disks / 2) * BLOCKS_PER_DISK;
            break;
        default:
            raid_data.num_blocks = (raid_data.num_disks - 1) * BLOCKS_PER_DISK;
    }

	raid_lock_init();
    return 0;
}

int read_raid(int blkn, uchar* data) {
    if (!raid_data.initialized || blkn < 0 || blkn >= raid_data.num_blocks) return -1;

	int disk, block;
    switch (raid_data.type) {
        case RAID0:
            disk = (blkn % raid_data.num_disks) + 1;
    		if (raid_data.status[disk] != OK) return -1;
    		block = blkn / raid_data.num_disks;
    		read_block(disk, block, data);
    		return 0;

        case RAID1:
            int offset = raid_data.num_disks / 2;
		    disk = blkn / BLOCKS_PER_DISK + 1;
    		block = blkn % BLOCKS_PER_DISK;
    		// Try reading from original or copied disk
    		if (raid_data.status[disk] == OK) read_block(disk, block, data);
   			else if (raid_data.status[disk + offset] == OK) read_block(disk + offset, block, data);
    		else return -1; // Reading failed

    		return 0;

        case RAID01:
            offset = raid_data.num_disks / 2;

    		disk = blkn % offset + 1;
    		block = blkn / offset;

    		if (raid_data.status[disk] != OK) {
        		if (raid_data.status[disk + offset] != OK) return -1;
        		// Reading from the copied disk
        		disk += offset;
    		}
    		read_block(disk, block, data);
    		return 0;

        case RAID4:
            disk = blkn % (raid_data.num_disks - 1) + 1;
    		block = blkn / (raid_data.num_disks - 1);
    		return read_with_parity(disk, block, data);

        case RAID5:
            disk = blkn % (raid_data.num_disks - 1) + 1;
    		block = blkn / (raid_data.num_disks - 1);
    		int parity = raid_data.num_disks - (block % raid_data.num_disks);
    		if (parity <= disk) disk += 1;
    		return read_with_parity(disk, block, data);

        default:
            return -1;
    }
}

int write_raid(int blkn, uchar* data) {
    if (raid_data.initialized == 0) return -1;

	int disk, block, status, offset;

    switch (raid_data.type) {
        case RAID0:
            disk = (blkn % raid_data.num_disks) + 1;
    		if (raid_data.status[disk] != OK) return -1;
    		block = blkn / raid_data.num_disks;
    		write_block(disk, block, data);
    		return 0;

        case RAID1:
            offset = raid_data.num_disks / 2;
		    disk = blkn / BLOCKS_PER_DISK + 1;
    		block = blkn % BLOCKS_PER_DISK;
    		status = -1;

    		// Write data to disk
    		if (raid_data.status[disk] == OK) {
        		write_block(disk, block, data);
        		status = 0;
    		}
    		// Write data to disk copy
    		if (raid_data.status[disk + offset] == OK) {
        		write_block(disk + offset, block, data);
        		status = 0;
    		}
    		return status;

        case RAID01:
            offset = raid_data.num_disks / 2;

    		disk = blkn % offset + 1;
    		block = blkn / offset;
    		status = -1;

    		// Write data to disk
    		if (raid_data.status[disk] == OK) {
        		write_block(disk, block, data);
        		status = 0;
    		}
    		// Write data to disk copy
    		if (raid_data.status[disk + offset] == OK) {
    		    write_block(disk + offset, block, data);
    		    status = 0;
    		}
    		return status;

        case RAID4:
		case RAID5:
    		int disk = blkn % (raid_data.num_disks - 1) + 1;
    		int block = blkn / (raid_data.num_disks - 1);
    		int parity;

    		if (raid_data.type == RAID4) {
     		   parity = raid_data.num_disks; // fixed parity disk
    		} else { // RAID5
     		   parity = raid_data.num_disks - (block % raid_data.num_disks);
      		   if (parity <= disk) disk += 1;
    		}
    		return write_with_parity(disk, block, parity, data);

		default:
            return -1;
    }
}

int disk_fail_raid(int diskn) {
    if (!raid_data.initialized || diskn < 1 || diskn > raid_data.num_disks || raid_data.status[diskn] == FAILED) return - 1;
    raid_data.status[diskn] = FAILED; // Label disk as failed if the input is valid
    return 0;
}

int disk_repaired_raid(int diskn) {
    if (!raid_data.initialized || diskn < 1 || diskn > raid_data.num_disks || raid_data.status[diskn] == OK) return - 1;
    raid_data.status[diskn] = OK;

	int offset, backup;
    // Data recovery if supported by RAID type
    switch (raid_data.type) {
        case RAID1:
            offset = raid_data.num_disks / 2;
    		backup = diskn <= offset ? diskn + offset : diskn - offset;
    		if (raid_data.status[backup] == FAILED) return -1;
    		copy_disk(backup, diskn);
    		return 0;

        case RAID01:
            if (diskn == raid_data.num_disks && (diskn & 1)) return -1;
    		offset = raid_data.num_disks / 2;
    		backup = diskn <= offset ? diskn + offset : diskn - offset;
    		if (raid_data.status[backup] == FAILED) return -1;
    		copy_disk(backup, diskn);
    		return 0;

        case RAID4:
		case RAID5:
            for (int i = 0; i < BLOCKS_PER_DISK; ++i) {
        		memset(buffer_tmp2, 0, BSIZE);
        		for (int j = 1; j <= raid_data.num_disks; ++j) {
            		if (diskn == j) continue;
            		if (raid_data.status[j] == FAILED) return -1;
            		read_block(j, i, buffer_tmp1);
            		for (int k = 0; k < BSIZE; ++k) buffer_tmp2[k] ^= buffer_tmp1[k];
        		}
        		write_block(diskn, i, buffer_tmp2);
    		}
    		return 0;

        default:
    }
    return 0;
}

int info_raid(uint *blkn, uint *blks, uint *diskn) {
    if (!raid_data.initialized)  return -1;

    *blkn = raid_data.num_blocks;
    *blks = BSIZE;
    *diskn = raid_data.num_disks;
    return 0;
}

int destroy_raid() {
    raid_data.initialized = 0;
    return 0;
}

// Helper function for data recovery (RAID4 and RAID5)
int recover_data(int disk, int block, uchar* data) {
    if (more_than_one_failed()) return -1;

    // Recover block data by XOR
    memset(data, 0, BSIZE);
    for (int i = 1; i <= raid_data.num_disks; i++) {
        if (i == disk) continue;
		if (!raid_data.status[i]) return -1;
        // Read data from block to the buffer
        read_block(i, block, buffer_tmp1);
        XOR_BLOCKS(data, buffer_tmp1);
    }
    return 0;
}

int write_with_parity(int disk, int block, int parity, uchar* data) {
    if (more_than_one_failed()) return -1;

    if (raid_data.status[disk] == OK) {
        // Regular write operation with parity update
        // Save old data to temporary buffer for parity update
        read_block(disk, block, buffer_tmp1);
        write_block(disk, block, data);

        // If parity block is valid continue to update parity
        // If block failed, writing is finished
        if (!raid_data.status[parity]) return 0;
    }
    // Prepare temporary buffer and calculate new parity
    memset(buffer_tmp2, 0, BSIZE);

    read_block(parity, block, buffer_tmp2);
    CALC_PARITY(buffer_tmp2, buffer_tmp1, data);
    write_block(parity, block, buffer_tmp2);
    return 0;
}
int read_with_parity(const int disk, const int block, uchar* data) {
    if (raid_data.status[disk] == OK) {
        read_block(disk, block, data);
        return 0;
    }
    return recover_data(disk, block, data);
}

void copy_disk(int from, int to) {
    // raid_lock_acquire_read(&raid_data.locks[from]);
    // raid_lock_acquire_write(&raid_data.locks[to]);
    for (int i = 0; i < BLOCKS_PER_DISK; i++) {
        read_block(from, i, buffer_tmp1);
        write_block(to, i, buffer_tmp1);
    }
    // raid_lock_release_read(&raid_data.locks[from]);
    // raid_lock_release_write(&raid_data.locks[to]);
}

int more_than_one_failed() {
    int failed = 0;
    for (int i = VIRTIO_RAID_DISK_START; i <= VIRTIO_RAID_DISK_END && failed < 2; i++) {
		if (raid_data.status[i] == FAILED) failed++;
	}
    return failed > 1;
}

// Added locks

int read_raid_locked(int blkn, uchar* data) {
	raid_lock_acquire_read();
	int ret = read_raid(blkn, data);
    raid_lock_release_read();
    return ret;
}

int write_raid_locked(int blkn, uchar* data) {
	raid_lock_acquire_write();
	int ret = write_raid(blkn, data);
	raid_lock_release_write();
	return ret;
}

int fail_raid_locked(int diskn) {
	raid_lock_acquire_write();
	int ret = disk_fail_raid(diskn);
	raid_lock_release_write();
	return ret;
}

int repair_raid_locked(int diskn) {
	raid_lock_acquire_write();
	int ret = disk_repaired_raid(diskn);
	raid_lock_release_write();
	return ret;
}

int info_raid_locked(uint *blkn, uint *blks, uint *diskn) {
	raid_lock_acquire_write();
	int ret = info_raid(blkn, blks, diskn);
	raid_lock_release_write();
	return ret;
}

int destroy_raid_locked() {
  raid_lock_acquire_write();
  int ret = destroy_raid();
  raid_lock_release_write();
  return ret;
}
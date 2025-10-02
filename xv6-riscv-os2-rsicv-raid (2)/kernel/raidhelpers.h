//
// Created by os on 8/11/25.
//

#ifndef OS2_RAIDHELPERS_H
#define OS2_RAIDHELPERS_H

void copy_disk(int from, int to);
int more_than_one_failed();
// Helper function for data recovery (RAID4 and RAID5)
int recover_data(int disk, int block, uchar* data);
int write_with_parity(int disk, int block, int parity, uchar* data);
int read_with_parity(const int disk, const int block, uchar* data);

#endif //OS2_RAIDHELPERS_H
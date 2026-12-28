/* PC test build helpers. */
#ifndef SO_PC_H
#define SO_PC_H

/* Where so_read_file finds config.ini and the account file. */
void so_pc_set_data_dir(const char *dir);
/* A replay write, as EXI.c hands one to SlippiMemoryWrite on the Wii (so_platform_win32.c's ring). */
void so_pc_replay_write(const unsigned char *buf, unsigned int len);

#endif

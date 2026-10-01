#ifndef KIT_SAVE_H
#define KIT_SAVE_H
/* Last 8 KiB of the 8 MiB Flash: 128 CRC-protected journal records. */
int kit_save_load(void);
int kit_save_poll(void);
#endif

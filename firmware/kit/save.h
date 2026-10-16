#ifndef KIT_SAVE_H
#define KIT_SAVE_H
/* Last 8 KiB of the 8 MiB Flash: 128 CRC-protected journal records. */
int kit_save_load(void);
int kit_save_poll(void);
/* Load the journal once per power cycle, whoever asks first. The launcher calls
   this before offering the motion page, so writing a record there cannot blank
   the player's progress: without it ksave would still be zeroed, and the record
   it writes would be a zeroed one. */
int kit_save_init(void);
/* Append a record carrying the current ksave plus the game-center motion
   settings. Unlike kit_save_poll this ignores changed() and the K_RUN guard: the
   caller is the launcher, where no DMA is in flight, so one sector erase costs a
   frame instead of stalling a fight. */
int kit_save_motion(void);
#endif

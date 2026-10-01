#ifndef MEMORY_H
#define MEMORY_H
/* Shared by the immutable OCR bootloader and the DDR application. */
#define APP_BASE 0x00800000u
#define APP_MAX_BYTES 0x00500000u
#define APP_FLASH_OFFSET 0x00200000u
#define APP_MAGIC 0x31505041u
#define APP_ABI 2u
#define MAILBOX_BASE 0xf9007e00
#define RELOAD_BASE 0xf9001000u
#define BOOT_STACK_TOP 0xf9000fc0
#define APP_STACK_TOP 0xf9007dc0
#endif

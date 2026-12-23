#include "SlippiFileWriter.h"
#include "SlippiMemory.h"
#include "alloc.h"
#include "debug.h"
#include "string.h"
#include "ff_utf8.h"
#include "net.h"

#include "Config.h"
#include "usbstorage.h"
#include "slippi_online/so_platform.h"
#include "slippi_online/so_alloc.h"

// Small writes can take longer than the game takes to produce the next block.
// Batch whole messages on the writer thread. Keep the offline buffer if the
// online arena isn't available.
#define READ_BUF_SIZE 4096
#define WRITE_BATCH_SIZE (32 * 1024)

#define THREAD_CYCLE_TIME_MS 100
#define THREAD_ERROR_TIME_MS 2000
#define LED_FLASH_TIME_MS 1000
#define SYNC_TIME_MS 10000	// so a replay survives if the console is turned off in a game

// Below the kernel's main thread (0x50), which answers the game: a replay can wait.
// Drive writes block in an IOS call, so they take no time from the other threads.
#define THREAD_PRIORITY 0x48

#define FOOTER_BUFFER_LENGTH 200

static u32 SlippiHandlerThread(void *arg);

// Thread stuff
static u32 Slippi_Thread;
extern char __slippi_stack_addr, __slippi_stack_size;

// File writing stuff
extern u8 wifi_mac_address[6]; // Used to identify replays

// File object
FIL currentFile;

// vars for metadata generation
u32 gameStartTime;

// timer for drive led
u32 driveTimer;

// flag for drive led timer
bool driveTimerSet;

// replays LED setting
bool replaysLED;

extern FATFS *devices[2];
extern char usb_drive_note[];	// usbstorage.c

void SlippiFileWriterInit(bool led)
{
	replaysLED = led;

	Slippi_Thread = do_thread_create(
		SlippiHandlerThread,
		((u32 *)&__slippi_stack_addr),
		((u32)(&__slippi_stack_size)),
		THREAD_PRIORITY);
	thread_continue(Slippi_Thread);
}

void SlippiFileWriterUpdateRegisters()
{
	if (driveTimerSet && TimerDiffMs(driveTimer) >= LED_FLASH_TIME_MS)
	{
		clear32(HW_GPIO_OUT, GPIO_SLOT_LED);
		driveTimerSet = false;
	}
}

void SlippiFileWriterShutdown()
{
	// Thread 0 is the caller: with replays off the writer never started, and
	// cancelling 0 stopped the kernel's exit here.
	if (Slippi_Thread)
		thread_cancel(Slippi_Thread, 0);
}

void flashLED()
{
	driveTimer = read32(HW_TIMER);
	if (!driveTimerSet)
	{
		set32(HW_GPIO_OUT, GPIO_SLOT_LED);
		driveTimerSet = true;
	}
}

//we cant include time.h so hardcode what we need
struct tm
{
	int tm_sec;
	int tm_min;
	int tm_hour;
	int tm_mday;
	int tm_mon;
	int tm_year;
};
extern struct tm *gmtime(u32 *time);

char *generateFileName()
{
	// // Add game start time
	// u8 dateTimeStrLength = sizeof "20171015T095717";
	// char *dateTimeBuf = (char *)malloc(dateTimeStrLength);
	// strftime(&dateTimeBuf[0], dateTimeStrLength, "%Y%m%dT%H%M%S", localtime(&gameStartTime));

	// std::string str(&dateTimeBuf[0]);
	// return StringFromFormat("Slippi/Game_%s.slp", str.c_str());

	static char pathStr[50];
	struct tm *tmp = gmtime(&gameStartTime);

	_sprintf(
		&pathStr[0], "/Slippi/Game_%02X%02X%02X%02X%02X%02X_%04d%02d%02dT%02d%02d%02d.slp",
		wifi_mac_address[0], wifi_mac_address[1], wifi_mac_address[2], wifi_mac_address[3],
		wifi_mac_address[4], wifi_mac_address[5], tmp->tm_year + 1900, tmp->tm_mon + 1,
		tmp->tm_mday, tmp->tm_hour, tmp->tm_min, tmp->tm_sec);

	return pathStr;
}

// A replay file on the drive the game isn't on, as on Slippi Nintendont, making its
// folder if it has none: a drive there from the start, or the SD card, never gets it
// otherwise, and then nothing is ever saved.
//
// FatFs permits concurrent file access on separate volumes. Keep the generated
// ASCII path private to this writer so a slow USB open cannot block SD reads
// behind the shared ff_utf8 conversion buffer. Mount changes still take the lock.
static FRESULT openReplay(FIL *file, const char *path)
{
	static TCHAR name[64];
	const char *drive = ConfigGetUseUSB() ? "sd:" : "usb:";
	unsigned n = 0;
	while (*drive)
		name[n++] = *drive++;
	unsigned folder = n + sizeof("/Slippi") - 1;
	while (*path) {
		if (n >= sizeof(name) / sizeof(name[0]) - 1)
			return FR_INVALID_NAME;
		name[n++] = *path++;
	}
	name[n] = 0;
	const BYTE mode = FA_CREATE_ALWAYS | FA_WRITE | FA_READ;
	FRESULT res = f_open(file, name, mode);
	if (res == FR_NO_PATH)
	{
		name[folder] = 0;
		res = f_mkdir(name);
		name[folder] = '/';
		if (res == FR_OK || res == FR_EXIST)
			res = f_open(file, name, mode);
	}
	return res;
}

FRESULT writeHeader(FIL *file)
{
	u8 header[] = {'{', 'U', 3, 'r', 'a', 'w', '[', '$', 'U', '#', 'l', 0, 0, 0, 0};

	u32 wrote;
	return f_write(file, header, sizeof(header), &wrote);
}

FRESULT completeFile(FIL *file, s32 lastFrame, u32 writtenByteCount)
{
	u8 footer[FOOTER_BUFFER_LENGTH];
	u32 writePos = 0;

	// Write opener
	u8 footerOpener[] = {'U', 8, 'm', 'e', 't', 'a', 'd', 'a', 't', 'a', '{'};
	u8 writeLen = sizeof(footerOpener);
	memcpy(&footer[writePos], footerOpener, writeLen);
	writePos += writeLen;

	// Write startAt
	// TODO: Figure out how to specify time zone
	char timeStr[] = "2011-10-08T07:07:09";
	int timeStrLen = strlen(timeStr);
	struct tm *tmp = gmtime(&gameStartTime);
	_sprintf(
		&timeStr[0], "%04d-%02d-%02dT%02d:%02d:%02d", tmp->tm_year + 1900,
		tmp->tm_mon + 1, tmp->tm_mday, tmp->tm_hour, tmp->tm_min, tmp->tm_sec);
	u8 startAtOpener[] = {'U', 7, 's', 't', 'a', 'r', 't', 'A', 't', 'S', 'U', (u8)timeStrLen};
	writeLen = sizeof(startAtOpener);
	memcpy(&footer[writePos], startAtOpener, writeLen);
	writePos += writeLen;
	writeLen = timeStrLen;
	memcpy(&footer[writePos], timeStr, writeLen);
	writePos += writeLen;

	// Write lastFrame
	u8 lastFrameOpener[] = {'U', 9, 'l', 'a', 's', 't', 'F', 'r', 'a', 'm', 'e', 'l'};
	writeLen = sizeof(lastFrameOpener);
	memcpy(&footer[writePos], lastFrameOpener, writeLen);
	writePos += writeLen;
	memcpy(&footer[writePos], &lastFrame, 4);
	writePos += 4;

	// Write console nickname
	u8 nickLen = strlen(SlippiGetConsoleNick());
	if (nickLen > 32) nickLen = 32;
	u8 consoleNickOpener[] = { 'U', 11, 'c', 'o', 'n', 's', 'o', 'l', 'e', 'N', 'i', 'c', 'k', 'S', 'U', nickLen };
	writeLen = sizeof(consoleNickOpener);
	memcpy(&footer[writePos], consoleNickOpener, writeLen);
	writePos += writeLen;
	memcpy(&footer[writePos], SlippiGetConsoleNick(), nickLen);
	writePos += nickLen;

	// Write closing
	u8 closing[] = {
		'U', 7, 'p', 'l', 'a', 'y', 'e', 'r', 's', '{', '}',
		'U', 8, 'p', 'l', 'a', 'y', 'e', 'd', 'O', 'n', 'S', 'U',
		10, 'n', 'i', 'n', 't', 'e', 'n', 'd', 'o', 'n', 't',
		'}', '}'};
	writeLen = sizeof(closing);
	memcpy(&footer[writePos], closing, writeLen);
	writePos += writeLen;

	// Write footer
	// Always seek first in case there was a previous failure with partial write
	FRESULT fRes = f_lseek(file, writtenByteCount + 15);
	if (fRes != FR_OK)
	{
		dbgprintf("Slippi: failed to seek before writing footer, errno: %d\r\n", fRes);
		return fRes;
	}

	u32 wrote;
	fRes = f_write(file, footer, writePos, &wrote);
	if (fRes != FR_OK)
	{
		dbgprintf("Slippi: failed to write footer, errno: %d\r\n", fRes);
		return fRes;
	}

	// Write length
	fRes = f_lseek(file, 11);
	if (fRes != FR_OK)
	{
		dbgprintf("Slippi: failed to seek before writing length, errno: %d\r\n", fRes);
		return fRes;
	}

	fRes = f_write(file, &writtenByteCount, 4, &wrote);
	if (fRes != FR_OK)
		dbgprintf("Slippi: failed to write length, errno: %d\r\n", fRes);
	
	return fRes;
}

static u32 SlippiHandlerThread(void *arg)
{
	dbgprintf("Slippi Thread ID: %d\r\n", thread_get_id());

	static SlpGameReader reader;
	static u8 fallback[READ_BUF_SIZE];
	u8 *readBuf = so_malloc(WRITE_BATCH_SIZE);
	u32 capacity = readBuf ? WRITE_BATCH_SIZE : sizeof(fallback);
	if (!readBuf)
		readBuf = fallback;
	u32 buffered = 0, highWater = 0, longestWrite = 0;
	static u64 memReadPos = 0;

	u32 writtenByteCount = 0;
	s32 lastFrame = 0;
	driveTimer = read32(HW_TIMER);
	driveTimerSet = false;

	bool failedToMount = false;
	bool currentFileOpen = false;
	bool currentFileValid = false;
	const bool use_usb = ConfigGetUseUSB() != 1;
	bool mounted = use_usb ? USBStorage_IsInserted_SlippiThread() : true;
	u32 syncTimer = read32(HW_TIMER);


	so_log("replay: game on %s, replays on %s, %s", use_usb ? "SD" : "USB", use_usb ? "USB" : "SD",
		mounted ? "ready" : "waiting for a USB drive");

	while (1)
	{
		// Cycle time, look at const definition for more info
		mdelay(THREAD_CYCLE_TIME_MS);

		if (use_usb)
		{
			if (!USBStorage_IsInserted_SlippiThread())
			{
				if (mounted)
				{
					// unmount (cannot fail so no need to check return value)
					so_fs_lock();
					f_mount_char(NULL, "usb:", 1);
					so_fs_unlock();
				}

				failedToMount = false;
				currentFileOpen = false;
				currentFileValid = false;
				buffered = 0;
				mounted = false;
				continue;
			}
			else if (!mounted && !failedToMount)
			{
				so_fs_lock();
				FRESULT mountResult = f_mount_char(devices[1], "usb:", 1);
				so_fs_unlock();
				if (mountResult != FR_OK)
				{
					so_log("replay: failed to mount usb, errno: %d", mountResult);

					// only attempt to mount once, user can retry by re-inserting the device.
					failedToMount = true;
					continue;
				}

				// ignore anything already in the buffer. users should not expect to record a
				// game if the usb device is inserted after game start.
				memReadPos = SlippiRestoreReadPos();
				mounted = true;
			}
			if (!mounted)
				continue;
		}

		while (1)
		{
			// Read from memory and write to file
			SlpMemError err = SlippiMemoryRead(&reader, readBuf + buffered, capacity - buffered, memReadPos);
			if (err)
			{
				so_log("replay: pending %u bytes, written %u, longest write %u ms",
					(unsigned)(SlippiRestoreReadPos() - memReadPos), (unsigned)writtenByteCount, (unsigned)longestWrite);
				buffered = 0;
				// all possible errors render the current file incompletable, so let's jump ahead
				currentFileValid = false;
				memReadPos = SlippiRestoreReadPos();
				if (currentFileOpen)
				{
					FRESULT closeResult = f_close(&currentFile);
					if (closeResult != FR_OK)
					{
						so_log("replay: failed to close incompletable file, errno: %d", closeResult);
					}
					else
					{
						currentFileOpen = false;
					}
				}
				so_log("replay: read error %d, stopped this game's file", err);
				break;
			}

			if (!currentFileValid && reader.lastReadResult.bytesAvailable < READ_BUF_SIZE && !reader.lastReadResult.isGameEnd)
			{
				if (replaysLED)
					flashLED();
				break;
			}

			if (reader.lastReadResult.isNewGame)
			{
				if (currentFileValid)
				{
					FRESULT completeResult = completeFile(&currentFile, lastFrame, writtenByteCount);
					if (completeResult != FR_OK)
					{
						so_log("replay: failed to complete dangling file, errno: %d", completeResult);
						break;
					}
					currentFileValid = false;
				}
				if (currentFileOpen)
				{
					FRESULT closeResult = f_close(&currentFile);
					if (closeResult != FR_OK)
					{
						so_log("replay: failed to close dangling file, errno: %d", closeResult);
						break;
					}
					currentFileOpen = false;
				}

				gameStartTime = GetCurrentTime();
				char *fileName = generateFileName();
				u32 openStart = so_time_ms();
				FRESULT fileOpenResult = openReplay(&currentFile, fileName);
				u32 openMs = so_time_ms() - openStart;
				if (openMs >= 500)
					so_log("replay: open took %u ms (result %d)", (unsigned)openMs, (int)fileOpenResult);
				if (fileOpenResult != FR_OK)
				{
					so_log("replay: failed to open %s, errno: %d", fileName, fileOpenResult);
					// A drive without a FAT volume cannot save this game. Don't
					// retry its directory lookup every 100 ms until the ring fills.
					if (fileOpenResult == FR_NO_FILESYSTEM)
						memReadPos += reader.lastReadResult.bytesRead;
					break;
				}

				currentFileOpen = true;
				writtenByteCount = 0;
				highWater = longestWrite = 0;
				syncTimer = read32(HW_TIMER);

				FRESULT writeHeaderResult = writeHeader(&currentFile);
				if (writeHeaderResult != FR_OK)
				{
					so_log("replay: failed to write header, errno: %d", writeHeaderResult);
					break;
				}

				currentFileValid = true;
				so_log("replay: saving %s (%s)", fileName, use_usb ? usb_drive_note : "on the SD card");
			}

			if (!currentFileValid)
			{
				// we can reach this state if we SlippiRestoreReadPos into 
				// the middle of a game due to usb insertion or SlpMemError
				// skip over and don't write anything until we see the start of a new game
				if (replaysLED)
					flashLED();
				memReadPos += reader.lastReadResult.bytesRead;
				break;
			}

			// The prefix is already copied out of the ring. Leave room for
			// the next whole message or flush now if it didn't fit.
			if (reader.lastReadResult.bytesAvailable > highWater)
				highWater = (u32)reader.lastReadResult.bytesAvailable;
			u32 batch = buffered + reader.lastReadResult.bytesRead;
			if (!reader.lastReadResult.isGameEnd && batch < capacity &&
			    reader.lastReadResult.bytesRead >= reader.lastReadResult.bytesAvailable)
			{
				buffered = batch;
				memReadPos += reader.lastReadResult.bytesRead;
				if (replaysLED)	// (a batch takes longer to fill than a flash lasts: the light stays on, as the setting says)
					flashLED();
				break;
			}
			if (!batch) {
				// A single command larger than the entire buffer cannot fit
				// on the next pass either. Never spin on zero-length writes.
				so_log("replay: command exceeds %u bytes, skipping file", (unsigned)capacity);
				f_close(&currentFile);
				currentFileOpen = currentFileValid = false;
				memReadPos = SlippiRestoreReadPos();
				break;
			}

			// A partial write may have moved the file pointer. Normal writes
			// are sequential and don't need to seek.
			FRESULT seekResult = f_tell(&currentFile) == writtenByteCount + 15 ? FR_OK :
				f_lseek(&currentFile, writtenByteCount + 15);
			if (seekResult != FR_OK)
			{
				so_log("replay: failed to seek before writing data, errno: %d", seekResult);
				break;
			}

			u32 started = so_time_ms();
			UINT wrote;
			FRESULT writeResult = f_write(&currentFile, readBuf, batch, &wrote);
			u32 elapsed = so_time_ms() - started;
			if (elapsed > longestWrite)
				longestWrite = elapsed;
			if (writeResult != FR_OK)
			{
				so_log("replay: failed to write data, errno: %d", writeResult);
				break;
			}
			else if (wrote != batch)
			{
				// The drive is full: give up on this game's file, or this would try again forever.
				so_log("replay: drive full after %u bytes", (unsigned)writtenByteCount);
				buffered = 0;
				f_close(&currentFile);
				currentFileOpen = false;
				currentFileValid = false;
				memReadPos = SlippiRestoreReadPos();
				break;
			}
			else
			{
				memReadPos += reader.lastReadResult.bytesRead;
				buffered = 0;
				writtenByteCount += wrote;
				lastFrame = reader.metadata.lastFrame;

				if (reader.lastReadResult.isGameEnd)
				{
					FRESULT completeResult = completeFile(&currentFile, lastFrame, writtenByteCount);
					if (completeResult != FR_OK)
					{
						// error is logged in completeFile
						break;
					}

					currentFileValid = false;
					FRESULT closeResult = f_close(&currentFile);
					if (closeResult != FR_OK)
					{
						so_log("replay: failed to close completed file, errno: %d", closeResult);
					}
					else
					{
						currentFileOpen = false;
						if (replaysLED)
							flashLED();
					}
					so_log("replay: saved %u bytes, last frame %d", (unsigned)writtenByteCount, (int)lastFrame);
					so_log("replay: batch %u, peak unread %u bytes, longest write %u ms",
						(unsigned)capacity, (unsigned)highWater, (unsigned)longestWrite);

					break;
				}
				else if (replaysLED)
					flashLED();

				if (TimerDiffMs(syncTimer) >= SYNC_TIME_MS)
				{
					syncTimer = read32(HW_TIMER);
					f_sync(&currentFile);
				}
			}
		}
	}

	return 0;
}

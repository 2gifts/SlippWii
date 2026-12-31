#ifndef __SLIPPI_MEMORY_H__
#define __SLIPPI_MEMORY_H__

#include "global.h"
#include "slippi_online/so_replay_reader.h"

enum
{
	SLP_CMD_UNKNOWN = 0x0,
	SLP_CMD_RECEIVE_COMMANDS = 0x35,
	SLP_CMD_RECEIVE_GAME_INFO = 0x36,
	SLP_CMD_RECEIVE_PRE_FRAME_UPDATE = 0x37,
	SLP_CMD_RECEIVE_POST_FRAME_UPDATE = 0x38,
	SLP_CMD_RECEIVE_GAME_END = 0x39,
};

typedef enum
{
	SLP_MEM_OK = 0,    /* (0) Succeeded */
	SLP_MEM_UNNEX_NG,  /* (1) Unnexpected new game */
	SLP_PL_MISSING,    /* (2) Expected a command byte with a payload size, but got something else */
	SLP_READ_OVERFLOW, /* (3) Overflow read, the read position requested is too far behind */
} SlpMemError;

typedef struct SlpMetadata
{
	s32 lastFrame;
} SlpMetadata;

typedef struct SlpReadResult
{
	u64 bytesAvailable;
	bool isNewGame;
	bool isGameEnd;
	u32 bytesRead;
} SlpReadResult;

#define PAYLOAD_SIZES_BUFFER_SIZE 0x100

typedef struct SlpGameReader
{
	u16 payloadSizes[PAYLOAD_SIZES_BUFFER_SIZE];
	u64 lastReadPos;
	SlpMetadata metadata;
	SlpReadResult lastReadResult;
} SlpGameReader;

struct recordingState 
{
	bool inGame;		// Are we currently in a game?
	u32 matchID;		// Unique ID for the current game
	u64 baseCursor;		// Base of the current game in the buffer
};
extern struct recordingState gameState;	// (SlippiMemory.c)

void SlippiMemoryInit();

void SlippiMemoryWrite(const u8 *buf, u32 len);

// The same game object should be passed to this function every call. This function
// will always read full payloads into the buffer, partial payloads will not be loaded
SlpMemError SlippiMemoryRead(SlpGameReader *reader, u8 *buf, u32 bufLen, u64 readPos);

// Will restore a read position 
u64 SlippiRestoreReadPos();

// Ranked's replay reader: the ring's view, and game starts latched into `starts` from now on
// (SlippiMemory.c; slippi_online/so_replay_reader.h)
void SlippiMemoryView(SoRing *ring, SoRrStarts *starts, u32 guard);

// Ranked's look at each write that starts a game (its 0x35 and, in the same write, its 0x36), on the
// writer's thread: slippi_online/so_exi.c sets it. NULL: none.
typedef void (*SlipMemStartHook)(const u8 *buf, u32 len);
void SlippiMemoryOnStart(SlipMemStartHook hook);

#endif

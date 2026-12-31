
#ifndef __COMMON_CONFIG_H__
#define __COMMON_CONFIG_H__

#include "Metadata.h"
#include "../config/MeleeCodes.h"

#define NIN_CFG_VERSION		0x0000000F

#define NIN_CFG_MAXPAD 4

// IF YOU CHANGE THE SIZE OF THIS struct YOU MUST BUMP NIN_CFG_VERSION AND UPDATE LoadNinCFG.
typedef struct NIN_CFG
{
	unsigned int		Magicbytes;		// 0x01070CF6
	unsigned int		Version;		// 0x00000001
	unsigned int		Config;
	unsigned int		VideoMode;
	unsigned int		Language;
	char				GamePath[255];
	unsigned int		GameID;
	unsigned char		MemCardBlocks;
	signed char			VideoScale;
	signed char			VideoOffset;
	unsigned char		Unused;
	unsigned int		UseUSB;			// 0 for SD, 1 for USB
	unsigned int		MeleeCodeOptions[MELEE_CODES_MAX_ID + 1]; // IDs are 0 indexed so add 1
	unsigned int		ReplaysLED; // 0: On, 1: Off
} NIN_CFG;

enum ninconfigbitpos
{
	NIN_CFG_BIT_CHEATS		= (0),
	NIN_CFG_BIT_DEBUGGER	= (1),	// Only for Wii Version
	NIN_CFG_BIT_DEBUGWAIT	= (2),	// Only for Wii Version
	NIN_CFG_BIT_MEMCARDEMU	= (3), // Disabled in Slippi Nintendont
	NIN_CFG_BIT_FORCE_WIDE	= (4),
	NIN_CFG_BIT_FORCE_PROG	= (5),
	NIN_CFG_BIT_REMLIMIT	= (6), // Disabled in Slippi Nintendont
	NIN_CFG_BIT_OSREPORT	= (7),
	NIN_CFG_BIT_LOG			= (8),
	NIN_CFG_BIT_LED			= (9),
	NIN_CFG_BIT_AUTO_BOOT	= (10),
	NIN_CFG_BIT_LAST		= (11),

	NIN_CFG_BIT_MC_MULTI	= (11),
	NIN_CFG_BIT_SKIP_IPL	= (12), // Disabled in Slippi Nintendont
	NIN_CFG_BIT_NETWORK		= (13),
	NIN_CFG_BIT_SLIPPI_REPLAYS	= (14),
	NIN_CFG_BIT_SLIPPI_PORT_A = (15),

	// SlippWii's own settings (1.4.0-beta.3), in bits that Slippi Nintendont and SlippWii 1.3 leave as
	// they find them: the file keeps its layout and its version, and the rollback beta and 1.3 go on
	// sharing /slippwii_nincfg.bin.
	NIN_CFG_BIT_SW_LCANCEL_FLASH = (16),	// Slippi Dolphin's "Flash Red on Failed L-Cancel"
	NIN_CFG_BIT_SW_NO_SHAKE	= (17),		// "Disable Screen Shake"
	NIN_CFG_BIT_SW_CENTER_HUD = (18),	// "Center Align 2P HUD"
	NIN_CFG_BIT_SW_FREEZE_FD = (19),	// "Freeze Final Destination Background"
	NIN_CFG_BIT_SW_DIAG_LOG	= (20),		// the kernel's log on the SD card (slippi_online/so_logfile.c)
	NIN_CFG_BIT_SW_NO_MUSIC	= (21),		// no music (1.5.0): how Slippi Dolphin silences the game's own
	NIN_CFG_BIT_SW_NO_CHAT	= (22),		// quick chat off (1.6.1), as Slippi Dolphin's "Quick Chat" setting: the
						// bit is the "off", so a settings file from before has it on, as it was
	NIN_CFG_BIT_SW_CHAT_DIRECT = (23),	// quick chat in Direct only (Dolphin's "Direct Only"); NO_CHAT wins
	NIN_CFG_BIT_SW_FRIENDLY	= (24),		// Slippi Dolphin's "Show Friendly Player Indicators"
	NIN_CFG_BIT_SW_AUTO_UPDATE = (25),	// "Auto Update" (the loader's, update.c): three bits, 25 to 27,
						// NIN_AUTO_UPDATE_*. The kernel never reads them
	NIN_CFG_BIT_SW_REPORTS	= (28),		// "Send Reports" (the loader's, reports.c): two bits, 28 and 29,
						// NIN_REPORTS_*. The kernel never reads them

	// Internal kernel settings.
	NIN_CFG_BIT_MC_SLOTB	= (31),	// Slot B image is loaded
};

enum ninconfig
{
	NIN_CFG_CHEATS		= (1<<NIN_CFG_BIT_CHEATS),
	NIN_CFG_DEBUGGER	= (1<<NIN_CFG_BIT_DEBUGGER),	// Only for Wii Version
	NIN_CFG_DEBUGWAIT	= (1<<NIN_CFG_BIT_DEBUGWAIT),	// Only for Wii Version
	NIN_CFG_MEMCARDEMU	= (1<<NIN_CFG_BIT_MEMCARDEMU),
	NIN_CFG_FORCE_WIDE	= (1<<NIN_CFG_BIT_FORCE_WIDE),
	NIN_CFG_FORCE_PROG	= (1<<NIN_CFG_BIT_FORCE_PROG),
	NIN_CFG_REMLIMIT	= (1<<NIN_CFG_BIT_REMLIMIT),
	NIN_CFG_OSREPORT	= (1<<NIN_CFG_BIT_OSREPORT),
	NIN_CFG_LOG			= (1<<NIN_CFG_BIT_LOG),
	NIN_CFG_LED			= (1<<NIN_CFG_BIT_LED),
	NIN_CFG_AUTO_BOOT	= (1<<NIN_CFG_BIT_AUTO_BOOT),

	NIN_CFG_MC_MULTI	= (1<<NIN_CFG_BIT_MC_MULTI),
	NIN_CFG_SKIP_IPL	= (1<<NIN_CFG_BIT_SKIP_IPL),
	NIN_CFG_NETWORK 	= (1<<NIN_CFG_BIT_NETWORK),
	NIN_CFG_SLIPPI_REPLAYS 	= (1<<NIN_CFG_BIT_SLIPPI_REPLAYS),
	NIN_CFG_SLIPPI_PORT_A 	= (1<<NIN_CFG_BIT_SLIPPI_PORT_A),

	NIN_CFG_SW_LCANCEL_FLASH = (1<<NIN_CFG_BIT_SW_LCANCEL_FLASH),
	NIN_CFG_SW_NO_SHAKE	= (1<<NIN_CFG_BIT_SW_NO_SHAKE),
	NIN_CFG_SW_CENTER_HUD	= (1<<NIN_CFG_BIT_SW_CENTER_HUD),
	NIN_CFG_SW_FREEZE_FD	= (1<<NIN_CFG_BIT_SW_FREEZE_FD),
	NIN_CFG_SW_DIAG_LOG	= (1<<NIN_CFG_BIT_SW_DIAG_LOG),
	NIN_CFG_SW_NO_MUSIC	= (1<<NIN_CFG_BIT_SW_NO_MUSIC),
	NIN_CFG_SW_NO_CHAT	= (1<<NIN_CFG_BIT_SW_NO_CHAT),
	NIN_CFG_SW_CHAT_DIRECT	= (1<<NIN_CFG_BIT_SW_CHAT_DIRECT),
	NIN_CFG_SW_FRIENDLY	= (1<<NIN_CFG_BIT_SW_FRIENDLY),
	NIN_CFG_SW_AUTO_UPDATE_MASK = (7<<NIN_CFG_BIT_SW_AUTO_UPDATE),
	NIN_CFG_SW_REPORTS_MASK	= (3<<NIN_CFG_BIT_SW_REPORTS),

	NIN_CFG_MC_SLOTB	= (1<<NIN_CFG_BIT_MC_SLOTB),
};

enum ninextrasettings
{
	//NIN_SETTINGS_MAX_PADS	= NIN_CFG_BIT_LAST,
	NIN_SETTINGS_AUTO_UPDATE = NIN_CFG_BIT_LAST,	// under "Auto Boot", the row above it
	NIN_SETTINGS_REPORTS,		// "Send Reports"
	NIN_SETTINGS_SEND_LOGS,		// "Send Logs Now": an action, not a setting
	NIN_SETTINGS_LANGUAGE,
	NIN_SETTINGS_VIDEO,
	NIN_SETTINGS_VIDEOMODE,
	NIN_SETTINGS_MEMCARDBLOCKS,
	NIN_SETTINGS_MEMCARDMULTI,
	NIN_SETTINGS_PAL50_PATCH,
	NIN_SETTINGS_SKIP_IPL,
	NIN_SETTINGS_VIDEO_WIDTH,
	NIN_SETTINGS_SCREEN_POSITION,
	NIN_SETTINGS_LAST,
};

// "Auto Update": how often a start looks for a newer SlippWii (NIN_CFG_SW_AUTO_UPDATE_MASK)
enum ninautoupdate
{
	NIN_AUTO_UPDATE_OFF = 0,
	NIN_AUTO_UPDATE_EACH_START,
	NIN_AUTO_UPDATE_DAILY,
	NIN_AUTO_UPDATE_WEEKLY,
	NIN_AUTO_UPDATE_MONTHLY,
	NIN_AUTO_UPDATE_LAST,
};

// "Send Reports": what a start does with a new problem report (NIN_CFG_SW_REPORTS_MASK)
enum ninreports
{
	NIN_REPORTS_ASK = 0,
	NIN_REPORTS_ALWAYS,
	NIN_REPORTS_OFF,
	NIN_REPORTS_LAST,
};

enum ninslippisettings
{
	NIN_SLIPPI_UPDATE,		// "Check for Updates" (loader/source/update.c): an action, not a setting
	NIN_SLIPPI_ACCOUNT,		// "Slippi Account" (loader/source/accounts.c): an action, not a setting
	NIN_SLIPPI_REPLAYS,		// (no "Slippi Networking" row since 1.6.1: SlippWii has it on, always)
	NIN_SLIPPI_REPLAYS_LED,
	NIN_SLIPPI_PORT_A,
	NIN_SLIPPI_CUSTOM_CODES,
	NIN_SLIPPI_DIAG_LOG,		// SlippWii's switches (NIN_CFG_SW_*)
	NIN_SLIPPI_LCANCEL_FLASH,
	NIN_SLIPPI_NO_SHAKE,
	NIN_SLIPPI_CENTER_HUD,
	NIN_SLIPPI_FREEZE_FD,
	NIN_SLIPPI_FRIENDLY,
	NIN_SLIPPI_NO_MUSIC,
	NIN_SLIPPI_QUICK_CHAT,		// (three ways: not one of slippwiiSwitches)
	NIN_SLIPPI_BLANK_1,		// (the "MELEE CODES" heading)
	NIN_SLIPPI_DYNAMIC_CODES_START,
};

enum ninvideomodeindex
{
//high bits
	NIN_VID_INDEX_AUTO			= (0),
	NIN_VID_INDEX_FORCE			= (1),
	NIN_VID_INDEX_NONE			= (2),
	NIN_VID_INDEX_FORCE_DF		= (4),
//low bits
	NIN_VID_INDEX_FORCE_PAL50	= (0),
	NIN_VID_INDEX_FORCE_PAL60	= (1),
	NIN_VID_INDEX_FORCE_NTSC	= (2),
	NIN_VID_INDEX_FORCE_MPAL	= (3),

	NIN_VID_INDEX_PROG			= (4),
	NIN_VID_INDEX_PATCH_PAL50	= (5),
};

enum ninvideomode
{
	NIN_VID_AUTO		= (NIN_VID_INDEX_AUTO		<<16),
	NIN_VID_FORCE		= (NIN_VID_INDEX_FORCE   	<<16),
	NIN_VID_NONE		= (NIN_VID_INDEX_NONE    	<<16),
	NIN_VID_FORCE_DF	= (NIN_VID_INDEX_FORCE_DF	<<16),

	NIN_VID_MASK		= NIN_VID_AUTO|NIN_VID_FORCE|NIN_VID_NONE|NIN_VID_FORCE_DF,

	NIN_VID_FORCE_PAL50	= (1<<NIN_VID_INDEX_FORCE_PAL50),
	NIN_VID_FORCE_PAL60	= (1<<NIN_VID_INDEX_FORCE_PAL60),
	NIN_VID_FORCE_NTSC	= (1<<NIN_VID_INDEX_FORCE_NTSC),
	NIN_VID_FORCE_MPAL	= (1<<NIN_VID_INDEX_FORCE_MPAL),

	NIN_VID_FORCE_MASK	= NIN_VID_FORCE_PAL50|NIN_VID_FORCE_PAL60|NIN_VID_FORCE_NTSC|NIN_VID_FORCE_MPAL,

	NIN_VID_PROG		= (1<<NIN_VID_INDEX_PROG),	//important to prevent blackscreens
	NIN_VID_PATCH_PAL50	= (1<<NIN_VID_INDEX_PATCH_PAL50), //different force behaviour
};

enum ninlanguage
{
	NIN_LAN_ENGLISH		= 0,
	NIN_LAN_GERMAN		= 1,
	NIN_LAN_FRENCH		= 2,
	NIN_LAN_SPANISH		= 3,
	NIN_LAN_ITALIAN		= 4,
	NIN_LAN_DUTCH		= 5,

	NIN_LAN_FIRST		= 0,
	NIN_LAN_LAST		= 6, 
/* Auto will use English for E/P region codes and 
   only other languages when these region codes are used: D/F/S/I/J  */

	NIN_LAN_AUTO		= -1, 
};

enum VideoModes
{
	GCVideoModeNone		= 0,
	GCVideoModePAL60	= 1,
	GCVideoModeNTSC		= 2,
	GCVideoModePROG		= 3,
};

enum SettingsPage
{
	PAGE_SETTINGS		= 0,
	PAGE_SLIPPI_SETTINGS	= 1,
};

//Mem0059 = 0, 0x04, 0x0080000
//Mem0123 = 1, 0x08, 0x0100000
//Mem0251 = 2, 0x10, 0x0200000
//Mem0507 = 3, 0x20, 0x0400000
//Mem1019 = 4, 0x40, 0x0800000
//Mem2043 = 5, 0x80, 0x1000000
#define MEM_CARD_MAX (5)
#define MEM_CARD_CODE(x) (1<<(x+2))
#define MEM_CARD_SIZE(x) (1<<(x+19))
#define MEM_CARD_BLOCKS(x) ((1<<(x+6))-5)

// bi2.bin region codes. (0x458)
enum BI2region_codes
{
	BI2_REGION_JAPAN	= 0,
	BI2_REGION_USA		= 1,
	BI2_REGION_PAL		= 2,
	BI2_REGION_SOUTH_KOREA	= 4,
};

#endif

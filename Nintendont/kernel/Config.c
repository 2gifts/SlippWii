#include "Config.h"
#include "debug.h"
#include "ff_utf8.h"

// BI2.bin region code.
u32 BI2region = 0;

void ConfigSyncBeforeRead( void )
{
	sync_before_read(ncfg, sizeof(NIN_CFG));
}

void ConfigInit( void )
{
	FIL cfg;
	u32 read;

	dbgprintf("CFGInit()\r\n");
	ConfigSyncBeforeRead();
	if (ncfg->Magicbytes != 0x01070CF6)
	{
		dbgprintf("Cfg not in memory, trying file\r\n");
		if (f_open_main_drive(&cfg, "/slippwii_nincfg.bin", FA_OPEN_EXISTING | FA_READ) != FR_OK)
		{
			dbgprintf("CFG:Failed to open config\r\n");
			Shutdown();
		}

		f_read( &cfg, ncfg, sizeof(NIN_CFG), &read );
		sync_after_write(ncfg, sizeof(NIN_CFG));
		f_close( &cfg );

		if( read != sizeof(NIN_CFG) )
		{
			dbgprintf("CFG:Failed to read config\r\n");
			Shutdown();
		}
		ConfigSyncBeforeRead();
	}

	// No "Slippi on Port A" in SlippWii: the Slippi device stays in slot B, where
	// online play needs it, and slot A is the emulated memory card's. The loader
	// clears it as well; this catches a config file from an older SlippWii.
	ncfg->Config &= ~NIN_CFG_SLIPPI_PORT_A;
	sync_after_write(ncfg, sizeof(NIN_CFG));

	//if( (read32(0) >> 8) == 0x47504F )	// PSO 1&2 disable cheats/debugging
	//{
	//	ncfg->Config &= ~(NIN_CFG_CHEATS|NIN_CFG_DEBUGGER|NIN_CFG_DEBUGWAIT);
	//}
}

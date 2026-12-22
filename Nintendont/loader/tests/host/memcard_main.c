/* Runs the loader's RestoreMemCard (source/MemCardRestore.c) once on the card file given, e.g.
 * "sd:/saves/GALE.raw", with "sd:" a folder ($SW_SD): tools/test_loader_memcard.py. Built with
 * SW_NO_MAIN, the stand-ins only (loader_stubs.c). */
#include "loader_stubs.h"

int RestoreMemCard(const char *MemCard);	/* (MemCard.h: its other function needs bool) */

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: memcard_host CARD\n");
		return 2;
	}
	printf("%d\n", RestoreMemCard(argv[1]));
	return 0;
}

/* Runs SlippWii_CheckCard once (tools/test_loader_card.py), with loader_stubs.c built with SW_NO_MAIN. */
#include "loader_stubs.h"
#include "slippwii.h"

int main(int argc, char **argv)
{
	(void)argc;
	SlippWii_CheckCard(argv[1]);
	printf("RESULT start\n");
	return 0;
}

#include <stdio.h>
__attribute__((constructor)) static void nobuf(void){ setvbuf(stdout,NULL,_IONBF,0); }

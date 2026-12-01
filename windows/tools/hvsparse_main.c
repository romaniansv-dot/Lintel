/* hvsparse pack SRC DST | hvsparse unpack SRC DST: see host/hvsparse.h. */
#include <stdio.h>
#include <string.h>

#include "hvsparse.h"

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "pack")) return hv_sparse_pack(argv[2], argv[3]) ? 1 : 0;
    if (argc == 4 && !strcmp(argv[1], "unpack")) {
        HvSparseError error = {0};
        int rc = hv_sparse_unpack_ex(argv[2], argv[3], NULL, NULL, &error);
        if (rc) fprintf(stderr, "unpack error kind=%d errno=%d position=%llu\n", (int)error.kind, error.system_errno, (unsigned long long)error.position);
        return rc ? 1 : 0;
    }
    fprintf(stderr, "usage: hvsparse pack|unpack SRC DST\n");
    return 2;
}

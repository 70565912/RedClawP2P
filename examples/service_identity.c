#include <rcp2p/rcp2p.h>
#include <stdio.h>

static int create_key_file(const char *path, const uint8_t key[32]) {
    FILE *file = fopen(path, "wbx");
    if (!file) {
        return 0;
    }
    size_t count = fwrite(key, 1, 32, file);
    int closed = fclose(file);
    if (count != 32 || closed != 0) {
        remove(path);
        return 0;
    }
    return 1;
}

int main(int argc, char **argv) {
    uint8_t private_seed[32];
    uint8_t public_key[32];
    if (argc != 3) {
        fputs("Usage: service_identity NEW_PRIVATE_FILE NEW_PUBLIC_FILE\n", stderr);
        return 2;
    }
    if (rcp2p_generate_service_identity(private_seed, public_key) != RCP2P_OK ||
        !create_key_file(argv[1], private_seed)) {
        return 1;
    }
    if (!create_key_file(argv[2], public_key)) {
        remove(argv[1]);
        return 1;
    }
    return 0;
}

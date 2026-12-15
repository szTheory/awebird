/* Boot the instruction cartridge through Metis and read one result per row. */
#include <awebird/machine.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sha256.h"

#define CHECK(expression) \
    do { \
        if (!(expression)) { \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #expression); \
            exit(1); \
        } \
    } while (0)

/* Screen order and the two-column layout are fixed by tools/generate-instructions.py. */
static const char *const rows[] = {"cbw", "cwd", "xlat", "cmc", "stc", "sahf", "lahf", "in-ax-dx", "int3", "pushf", "popf", "int-n", "into", "rep", "lock", "trap",
                                     "das", "aaa", "aas", "aam", "aad",
                                     "div", "idiv", "div-err", "bound",
                                     "push-sp", "pop-rm", "enter", "ins", "outs", "alu-imm", "wait", "fpo"};
enum { ROWS = sizeof(rows) / sizeof(rows[0]), ROWS_PER_COLUMN = (ROWS + 1) / 2, RUN_FRAMES = 24 };

typedef enum { PASSED, FAILED, NOT_RUN } row_status;
static const char *const status_names[] = {"PASS", "FAIL", "nothing"};

static uint8_t *read_exact(const char *path, size_t size)
{
    uint8_t *bytes = malloc(size);
    FILE *file = fopen(path, "rb");
    CHECK(bytes && file);
    CHECK(fread(bytes, 1, size, file) == size);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
    return bytes;
}

static void hex_digest(const void *bytes, size_t size, char text[SHA256_BYTES * 2 + 1])
{
    uint8_t digest[SHA256_BYTES];
    awb_sha256(bytes, size, digest);
    for (unsigned i = 0; i < SHA256_BYTES; ++i) snprintf(text + i * 2, 3, "%02x", digest[i]);
}

static void file_digest(const char *path, char text[SHA256_BYTES * 2 + 1])
{
    FILE *file = fopen(path, "rb");
    CHECK(file && fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file);
    CHECK(size > 0 && fclose(file) == 0);
    uint8_t *bytes = read_exact(path, (size_t)size);
    hex_digest(bytes, (size_t)size, text);
    free(bytes);
}

/* PASS is drawn in palette 0 and FAIL in the reversed palette 1. */
static row_status read_row(const uint8_t *pixels, unsigned position)
{
    unsigned line = position % ROWS_PER_COLUMN, column = position / ROWS_PER_COLUMN;
    const uint8_t *at = pixels + 8u * (1 + line) * AWB_WIDTH + 8u * (10 + 14 * column);
    if (at[0] == 255 && at[1] == 0) return PASSED;
    if (at[0] == 0 && at[1] == 255) return FAILED;
    return NOT_RUN;
}

/* Returns the frame after RUN_FRAMES, or exits with the fault. */
static void run(const uint8_t *firmware, const char *cart_path,
                uint8_t pixels[AWB_HEIGHT * AWB_WIDTH])
{
    uint8_t *cart = read_exact(cart_path, AWB_ROM_BYTES);
    awb_machine *machine = awb_create(NULL);
    CHECK(machine);
    CHECK(awb_load_with_firmware(machine, cart, AWB_ROM_BYTES, firmware,
                                 AWB_FIRMWARE_BYTES) == AWB_OK);
    const awb_frame *frame = NULL;
    for (unsigned i = 0; i < RUN_FRAMES; ++i) {
        awb_status status = awb_run_frame(machine, 0, &frame);
        if (status != AWB_OK) {
            awb_execution action = awb_get_execution(machine);
            fprintf(stderr, "%s at clock %llu, address %05x, opcode %02x\n",
                    awb_status_string(status), (unsigned long long)action.clocks,
                    (unsigned)action.instruction_address, action.opcode);
            exit(1);
        }
    }
    CHECK(awb_get_boot(machine).cartridge_entered);
    memcpy(pixels, frame->pixels, AWB_HEIGHT * AWB_WIDTH);
    awb_destroy(machine);
    free(cart);
}

/* Every row must pass, except broken_row, which must fail. */
static int check_rows(const uint8_t *pixels, const char *broken_row)
{
    int failures = 0;
    for (unsigned i = 0; i < ROWS; ++i) {
        row_status wanted = broken_row && !strcmp(rows[i], broken_row) ? FAILED : PASSED;
        row_status actual = read_row(pixels, i);
        if (actual != wanted) {
            fprintf(stderr, "instructions_metis: row %s expected %s got %s\n", rows[i],
                    status_names[wanted], status_names[actual]);
            ++failures;
        }
    }
    return failures;
}

static void capture(const char *directory, const char *commit, const char *binary,
                    const uint8_t *firmware, const char *cart_path, const uint8_t *pixels)
{
    char path[4096], binary_sha[65], firmware_sha[65], cart_sha[65], frame_sha[65];
    file_digest(binary, binary_sha);
    hex_digest(firmware, AWB_FIRMWARE_BYTES, firmware_sha);
    file_digest(cart_path, cart_sha);
    hex_digest(pixels, AWB_HEIGHT * AWB_WIDTH, frame_sha);

    CHECK((size_t)snprintf(path, sizeof(path), "%s/metis.pgm", directory) < sizeof(path));
    FILE *file = fopen(path, "wb");
    CHECK(file);
    fprintf(file, "P5\n%u %u\n255\n", AWB_WIDTH, AWB_HEIGHT);
    CHECK(fwrite(pixels, 1, AWB_HEIGHT * AWB_WIDTH, file) == AWB_HEIGHT * AWB_WIDTH);
    CHECK(fclose(file) == 0);

    CHECK((size_t)snprintf(path, sizeof(path), "%s/metis.json", directory) < sizeof(path));
    file = fopen(path, "wb");
    CHECK(file);
    fprintf(file, "{\n  \"host\": \"metis\",\n  \"commit\": \"%s\",\n"
            "  \"binary_sha256\": \"%s\",\n  \"firmware_sha256\": \"%s\",\n"
            "  \"cart_sha256\": \"%s\",\n  \"frame_sha256\": \"%s\",\n  \"rows\": {",
            commit, binary_sha, firmware_sha, cart_sha, frame_sha);
    for (unsigned i = 0; i < ROWS; ++i)
        fprintf(file, "%s\n    \"%s\": \"%s\"", i ? "," : "", rows[i],
                status_names[read_row(pixels, i)]);
    fprintf(file, "\n  }\n}\n");
    CHECK(!ferror(file) && fclose(file) == 0);
}

int main(int argc, char **argv)
{
    CHECK(argc == 5 || (argc == 8 && !strcmp(argv[5], "--capture-dir")));
    const char *broken_row = argv[4];
    bool listed = false;
    for (unsigned i = 0; i < ROWS; ++i) listed |= !strcmp(rows[i], broken_row);
    CHECK(listed);

    uint8_t *firmware = read_exact(argv[1], AWB_FIRMWARE_BYTES);
    static uint8_t good[AWB_HEIGHT * AWB_WIDTH], broken[AWB_HEIGHT * AWB_WIDTH];
    run(firmware, argv[2], good);
    run(firmware, argv[3], broken);
    int failures = check_rows(good, NULL) + check_rows(broken, broken_row);
    if (failures) return 1;
    if (argc == 8) {
        /* The commit is copied into JSON, so accept only an object name. */
        CHECK(strlen(argv[7]) == strspn(argv[7], "0123456789abcdef") && strlen(argv[7]) <= 40);
        capture(argv[6], argv[7], argv[0], firmware, argv[2], good);
    }
    for (unsigned i = 0; i < ROWS; ++i)
        printf("instructions_metis: row %s PASS; broken cart %s\n", rows[i],
               strcmp(rows[i], broken_row) ? "PASS" : "FAIL");
    free(firmware);
    return 0;
}

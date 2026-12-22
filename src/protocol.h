#ifndef PDC_PROTOCOL_H
#define PDC_PROTOCOL_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

enum { REC = 12, REGION = 1024, CAPS = 51, REPORT = 64 };
typedef enum { INVALID, BLANK, SAVED } RecordKind;
typedef struct { int mode, emark, epr, mv, ma; } Profile;
typedef struct {
    uint64_t unit;   /* IORegistry attachment, not the cable's serial number */
    uint8_t firmware, config[REC], cache[CAPS];
    RecordKind kind;
    bool cache_ok;
} Snapshot;

// Every event means a specific operation is starting. Only the final
// successful readback result may mark all stages as complete.
typedef enum { STAGE_CONNECT=1, STAGE_COMPARE, STAGE_UNLOCK, STAGE_ERASE,
               STAGE_WRITE, STAGE_LOCK, STAGE_VERIFY } ProgramStage;
typedef struct { void (*notify)(void *,ProgramStage); void *context; } Progress;
typedef struct Bus Bus;
struct Bus {
    void *ctx;
    uint64_t unit;
    bool (*before_unlock)(Bus *);
    bool (*send)(Bus *, const uint8_t packet[REPORT]);
    int (*next)(Bus *, uint8_t packet[REPORT+1], unsigned timeoutMs);
    char error[240];
    bool attempted;
    Progress progress;
};

bool pdc_valid(Profile p);
bool pdc_encode(Profile p, uint8_t dest[REC]);
RecordKind pdc_decode(const uint8_t data[REC], Profile *result);
bool pdc_cache_valid(const uint8_t data[CAPS]);
bool pdc_read(Bus *bus, Snapshot *out);
bool pdc_program(Bus *bus, const Snapshot *expected, Profile target, Snapshot *after);
bool pdc_selftest(void);
#endif

#ifndef PDC_DEVICE_H
#define PDC_DEVICE_H
#include "protocol.h"
enum { MISSING=0, FOUND, MULTIPLE, MISMATCH };
int probe(uint64_t *unit);
bool operate(uint64_t unit, const Snapshot *old, const Profile *next,
             Snapshot *output, bool *attempted, char problem[240],Progress progress);
#endif

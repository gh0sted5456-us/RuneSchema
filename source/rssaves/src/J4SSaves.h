#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef J4S_EXPORTS
#define J4S_API __declspec(dllexport)
#else
#define J4S_API
#endif

enum J4SSaveStatus {
    J4S_OK = 0,
    J4S_MISSING = 1,
    J4S_CONFLICT = 2,
    J4S_INVALID = 3,
    J4S_BUSY = 4,
    J4S_INCOMPATIBLE = 5,
    J4S_STORAGE_ERROR = 6,
    J4S_UNAVAILABLE = 7,
    J4S_BUFFER_TOO_SMALL = 8
};

// All output pointers are required. A null buffer with zero capacity queries the size.
J4S_API int J4SSavesReadV1(const char* character, const char* owner, int64_t* revision, int32_t* schema,
                  void* buffer, uint32_t capacity, uint32_t* size);
J4S_API int J4SSavesWriteV1(const char* character, const char* owner, int64_t expected, int32_t schema,
                   const void* payload, uint32_t size, int64_t* revision);
// Removes one section. expected is the newest revision being removed (0: the stored one); a newer
// stored copy returns J4S_CONFLICT. A tombstone keeps older embedded copies from returning.
J4S_API int J4SSavesDeleteV1(const char* character, const char* owner, int64_t expected);
// Writes a JSON array of {"owner","revision","schema","size"} for one character, without payloads.
// Not NUL-terminated. A null buffer with zero capacity queries the size.
J4S_API int J4SSavesListV1(const char* character, char* buffer, uint32_t capacity, uint32_t* size);
// The revision of owner's section in the latest native save of character that the game acknowledged
// as written on this runtime (Steam or PC Game Pass), and that save's generation (the game's
// SaveCount). A write through J4SSavesWriteV1 is in the local store only; it is not on disk in the
// character save until a later acknowledged save embeds it. Use this to confirm that it was:
//   J4S_OK       *revision is the embedded revision, *saveGeneration its save's generation.
//   J4S_MISSING  no acknowledged save yet (*saveGeneration 0), or the latest acknowledged save does
//                not embed this section (*saveGeneration set, *revision 0), for example in
//                companion mode or after a delete.
// A store commit, a queued or failed save, a companion copy, or another character's or runtime's
// save never counts. Receipts persist across restarts.
J4S_API int J4SSavesEmbeddedRevisionV1(const char* character, const char* owner, int64_t* revision,
                                       int64_t* saveGeneration);

#undef J4S_API

#ifdef __cplusplus
}
#endif

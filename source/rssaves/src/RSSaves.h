#pragma once
// RSSaves C API. These are the J4SSaves calls (J4SSaves.h) under RSSaves' name. Both sets are
// exported by RSSaves.dll and reach the same sections, so a mod can use either.
// Find the module with GetModuleHandleW(L"RSSaves.dll"), then GetProcAddress.
// Status values are J4SSaveStatus from J4SSaves.h.
#include "J4SSaves.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef J4S_EXPORTS
#define RSSAVES_API __declspec(dllexport)
#else
#define RSSAVES_API
#endif

// See J4SSavesReadV1 and the other declarations in J4SSaves.h for each call's contract.
RSSAVES_API int RSSavesReadV1(const char* character, const char* owner, int64_t* revision, int32_t* schema,
                              void* buffer, uint32_t capacity, uint32_t* size);
RSSAVES_API int RSSavesWriteV1(const char* character, const char* owner, int64_t expected, int32_t schema,
                               const void* payload, uint32_t size, int64_t* revision);
RSSAVES_API int RSSavesDeleteV1(const char* character, const char* owner, int64_t expected);
RSSAVES_API int RSSavesListV1(const char* character, char* buffer, uint32_t capacity, uint32_t* size);
RSSAVES_API int RSSavesEmbeddedRevisionV1(const char* character, const char* owner, int64_t* revision,
                                          int64_t* saveGeneration);

#undef RSSAVES_API

#ifdef __cplusplus
}
#endif

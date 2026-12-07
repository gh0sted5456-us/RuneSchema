#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RsCoreQuery RsCoreQuery;

// Free a NUL-terminated UTF-8 string returned by any rs_core_* function.
void rs_core_free_string(char* ptr);

// ---------------- Unified Search Query Engine ----------------
// Parses Helpy/AssetSearch boolean syntax (AND, OR, NOT/-, parentheses, "phrases")
// using consistent lowercase normalization so server and client never drift.
RsCoreQuery* rs_core_query_compile(const char* query_utf8);
bool rs_core_query_is_empty(const RsCoreQuery* query);
bool rs_core_query_is_plain(const RsCoreQuery* query);
bool rs_core_query_matches(const RsCoreQuery* query, const char* haystack_utf8);
void rs_core_query_free(RsCoreQuery* query);

// ---------------- Mod Map Cache Reconciliation ----------------
// Prunes mod-maps/index.json entries and orphaned images/*.png whose owning mod
// is not in installed_owners_json_utf8 (JSON array of lowercase owner strings).
size_t rs_core_mod_maps_prune_uninstalled(
    const char* cache_dir_utf8,
    const char* installed_owners_json_utf8);

// Reconciles mod-maps/index.json against an authoritative live session snapshot:
// removes any area/marker key not in the live sets and deletes orphaned images/*.png.
size_t rs_core_mod_maps_reconcile_live(
    const char* cache_dir_utf8,
    const char* live_area_keys_json_utf8,
    const char* live_marker_keys_json_utf8);

// ---------------- Recovery Vault Persistence ----------------
// Atomically updates an item's stack count (clamped 1..10000) in recovery-vault.json,
// keeping both top-level "count" and native "record" count keys in sync.
// On error, returns false and optionally allocates an error message in *err_out.
bool rs_core_vault_set_item_count(
    const char* rssaves_root_utf8,
    const char* vault_id_utf8,
    int32_t new_count,
    char** err_out);

// Normalizes a Vault custom tag / box name (strips leading '#', collapses whitespace, max 40 chars).
// Caller must free the returned string with rs_core_free_string().
char* rs_core_vault_normalize_tag(const char* raw_utf8);

// ---------------- Pak-Bundled RuneSchema Staging ----------------
// Extracts cooked `RuneSchema/<subloader>/*` files from a mod's `.pak` archives into
// `<cache_dir>/pak-runeschema/<mod_name>/` (stamp-cached by pak size+mtime).
// Returns 1 if staged files exist (and allocates *stage_dir_out), 0 if none, -1 on error.
int32_t rs_core_pak_sync_runeschema(
    const char* mod_dir_utf8,
    const char* cache_dir_utf8,
    const char* mod_name_utf8,
    char** stage_dir_out,
    char** err_out);

#ifdef __cplusplus
}
#endif

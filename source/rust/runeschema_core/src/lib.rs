pub mod mod_maps;
pub mod pak_fs;
pub mod query;
pub mod vault;

use std::ffi::{CStr, CString};
use std::os::raw::c_char;
use std::panic::catch_unwind;
use std::path::Path;

fn cstr_to_str<'a>(ptr: *const c_char) -> Option<&'a str> {
    if ptr.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(ptr) }.to_str().ok()
}

fn into_c_string(s: String) -> *mut c_char {
    CString::new(s)
        .unwrap_or_else(|_| CString::new("").unwrap())
        .into_raw()
}

#[no_mangle]
pub extern "C" fn rs_core_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        let _ = catch_unwind(|| unsafe {
            drop(CString::from_raw(ptr));
        });
    }
}

#[no_mangle]
pub extern "C" fn rs_core_query_compile(query_utf8: *const c_char) -> *mut query::QueryExpr {
    catch_unwind(|| {
        let text = cstr_to_str(query_utf8).unwrap_or("");
        Box::into_raw(Box::new(query::QueryExpr::parse(text)))
    })
    .unwrap_or(std::ptr::null_mut())
}

#[no_mangle]
pub extern "C" fn rs_core_query_is_empty(q: *const query::QueryExpr) -> bool {
    if q.is_null() {
        return true;
    }
    catch_unwind(|| unsafe { (*q).is_empty() }).unwrap_or(true)
}

#[no_mangle]
pub extern "C" fn rs_core_query_is_plain(q: *const query::QueryExpr) -> bool {
    if q.is_null() {
        return true;
    }
    catch_unwind(|| unsafe { (*q).is_plain() }).unwrap_or(true)
}

#[no_mangle]
pub extern "C" fn rs_core_query_matches(
    q: *const query::QueryExpr,
    haystack_utf8: *const c_char,
) -> bool {
    if q.is_null() {
        return true;
    }
    catch_unwind(|| {
        let hay = cstr_to_str(haystack_utf8).unwrap_or("");
        unsafe { (*q).matches(hay) }
    })
    .unwrap_or(false)
}

#[no_mangle]
pub extern "C" fn rs_core_query_free(q: *mut query::QueryExpr) {
    if !q.is_null() {
        let _ = catch_unwind(|| unsafe {
            drop(Box::from_raw(q));
        });
    }
}

#[no_mangle]
pub extern "C" fn rs_core_mod_maps_prune_uninstalled(
    cache_dir_utf8: *const c_char,
    installed_owners_json_utf8: *const c_char,
) -> usize {
    catch_unwind(|| {
        let Some(cache_dir) = cstr_to_str(cache_dir_utf8) else {
            return 0;
        };
        let owners_json = cstr_to_str(installed_owners_json_utf8).unwrap_or("[]");
        let owners: Vec<String> = serde_json::from_str(owners_json).unwrap_or_default();
        mod_maps::prune_uninstalled_mods(Path::new(cache_dir), &owners)
    })
    .unwrap_or(0)
}

#[no_mangle]
pub extern "C" fn rs_core_mod_maps_reconcile_live(
    cache_dir_utf8: *const c_char,
    live_area_keys_json_utf8: *const c_char,
    live_marker_keys_json_utf8: *const c_char,
) -> usize {
    catch_unwind(|| {
        let Some(cache_dir) = cstr_to_str(cache_dir_utf8) else {
            return 0;
        };
        let area_json = cstr_to_str(live_area_keys_json_utf8).unwrap_or("[]");
        let marker_json = cstr_to_str(live_marker_keys_json_utf8).unwrap_or("[]");
        let area_keys: Vec<String> = serde_json::from_str(area_json).unwrap_or_default();
        let marker_keys: Vec<String> = serde_json::from_str(marker_json).unwrap_or_default();
        mod_maps::reconcile_live_keys(Path::new(cache_dir), &area_keys, &marker_keys)
    })
    .unwrap_or(0)
}

#[no_mangle]
pub extern "C" fn rs_core_vault_set_item_count(
    rssaves_root_utf8: *const c_char,
    vault_id_utf8: *const c_char,
    new_count: i32,
    err_out: *mut *mut c_char,
) -> bool {
    catch_unwind(|| {
        let Some(root) = cstr_to_str(rssaves_root_utf8) else {
            if !err_out.is_null() {
                unsafe { *err_out = into_c_string("Invalid rssaves_root path".into()) };
            }
            return false;
        };
        let Some(vault_id) = cstr_to_str(vault_id_utf8) else {
            if !err_out.is_null() {
                unsafe { *err_out = into_c_string("Invalid vault_id".into()) };
            }
            return false;
        };
        match vault::set_vault_item_count(Path::new(root), vault_id, new_count) {
            Ok(updated) => updated,
            Err(e) => {
                if !err_out.is_null() {
                    unsafe { *err_out = into_c_string(e) };
                }
                false
            }
        }
    })
    .unwrap_or(false)
}

#[no_mangle]
pub extern "C" fn rs_core_vault_normalize_tag(raw_utf8: *const c_char) -> *mut c_char {
    catch_unwind(|| {
        let raw = cstr_to_str(raw_utf8).unwrap_or("");
        into_c_string(vault::normalize_custom_tag(raw))
    })
    .unwrap_or(std::ptr::null_mut())
}

#[no_mangle]
pub extern "C" fn rs_core_pak_sync_runeschema(
    mod_dir_utf8: *const c_char,
    cache_dir_utf8: *const c_char,
    mod_name_utf8: *const c_char,
    stage_dir_out: *mut *mut c_char,
    err_out: *mut *mut c_char,
) -> i32 {
    catch_unwind(|| {
        let Some(mod_dir) = cstr_to_str(mod_dir_utf8) else {
            return -1;
        };
        let Some(cache_dir) = cstr_to_str(cache_dir_utf8) else {
            return -1;
        };
        let Some(mod_name) = cstr_to_str(mod_name_utf8) else {
            return -1;
        };
        match pak_fs::sync_pak_runeschema(Path::new(mod_dir), Path::new(cache_dir), mod_name) {
            Ok(Some(dir)) => {
                if !stage_dir_out.is_null() {
                    unsafe { *stage_dir_out = into_c_string(dir.to_string_lossy().into_owned()) };
                }
                1
            }
            Ok(None) => 0,
            Err(e) => {
                if !err_out.is_null() {
                    unsafe { *err_out = into_c_string(e) };
                }
                -1
            }
        }
    })
    .unwrap_or(-1)
}

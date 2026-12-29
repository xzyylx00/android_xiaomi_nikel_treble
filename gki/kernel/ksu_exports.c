// SPDX-License-Identifier: GPL-2.0
/*
 * Board-specific KernelSU LKM export shim.
 *
 * The 6.6.144 nikel zram kernel was built without KernelSU's kernel-side
 * patches.  KernelSU's LKM references symbols that exist in vmlinux but are
 * not exported.  This translation unit only publishes those existing
 * symbols; it does not change their definitions or layout.
 *
 * Generated from the undefined-symbol set of the externally built
 * kernelsu.ko against this exact kernel.  Prototypes are intentionally
 * opaque: the module is rebuilt against the Module.symvers produced by
 * this kernel, so the genksyms CRC of every entry matches the module.
 *
 * 6.6.165 note: task_work_add is now exported by upstream
 * kernel/task_work.c (EXPORT_SYMBOL_GPL, from "ANDROID: export symbols
 * needed by Rust Binder"), so its duplicate entry was dropped from this
 * shim.  64 symbols remain (was 65 in 6.6.144).
 */
#include <linux/export.h>

extern void alloc_uid(void);
extern void anon_inode_getfile_secure(void);
extern void __arm64_sys_close(void);
extern void __arm64_sys_setns(void);
extern void __arm64_sys_unshare(void);
extern void avc_has_perm(void);
extern void avc_ss_reset(void);
extern void avtab_alloc(void);
extern void avtab_destroy(void);
extern void avtab_insert_nonunique(void);
extern void avtab_search_node(void);
extern void avtab_search_node_next(void);
extern void bpf_get_btf_vmlinux(void);
extern void btf_find_by_name_kind(void);
extern void btf_name_by_offset(void);
extern void btf_type_skip_modifiers(void);
extern void change_pid(void);
extern void cond_compute_av(void);
extern void copy_to_kernel_nofault(void);
extern void current_is_single_threaded(void);
extern void ebitmap_cmp(void);
extern void ebitmap_contains(void);
extern void ebitmap_destroy(void);
extern void ebitmap_get_bit(void);
extern void ebitmap_set_bit(void);
extern void ext4_unregister_sysfs(void);
extern void __hashtab_insert(void);
extern void init_mm(void);
extern void kallsyms_lookup(void);
extern void kallsyms_lookup_name(void);
extern void kallsyms_lookup_size_offset(void);
extern void kallsyms_on_each_symbol(void);
extern void mls_compute_context_len(void);
extern void mls_context_to_sid(void);
extern void mls_sid_to_context(void);
extern void mntns_operations(void);
extern void ns_get_path(void);
extern void path_mount(void);
extern void path_umount(void);
extern void policydb_context_isvalid(void);
extern void policydb_destroy(void);
extern void policydb_filenametr_search(void);
extern void policydb_load_isids(void);
extern void policydb_read(void);
extern void policydb_write(void);
extern void seccomp_filter_release(void);
extern void security_bounded_transition(void);
extern void selinux_blob_sizes(void);
extern void selinux_state(void);
extern void selinux_status_update_policyload(void);
extern void selnl_notify_policyload(void);
extern void set_cred_ucounts(void);
extern void __set_fixmap(void);
extern void set_fs_pwd(void);
extern void sidtab_context_to_sid(void);
extern void sidtab_destroy(void);
extern void sidtab_search_entry(void);
extern void sidtab_sid2str_get(void);
extern void sidtab_sid2str_put(void);
extern void strncpy_from_user_nofault(void);
extern void symtab_insert(void);
extern void symtab_search(void);
extern void __tracepoint_sys_enter(void);

EXPORT_SYMBOL(alloc_uid);
EXPORT_SYMBOL(anon_inode_getfile_secure);
EXPORT_SYMBOL(__arm64_sys_close);
EXPORT_SYMBOL(__arm64_sys_setns);
EXPORT_SYMBOL(__arm64_sys_unshare);
EXPORT_SYMBOL(avc_has_perm);
EXPORT_SYMBOL(avc_ss_reset);
EXPORT_SYMBOL(avtab_alloc);
EXPORT_SYMBOL(avtab_destroy);
EXPORT_SYMBOL(avtab_insert_nonunique);
EXPORT_SYMBOL(avtab_search_node);
EXPORT_SYMBOL(avtab_search_node_next);
EXPORT_SYMBOL(bpf_get_btf_vmlinux);
EXPORT_SYMBOL(btf_find_by_name_kind);
EXPORT_SYMBOL(btf_name_by_offset);
EXPORT_SYMBOL(btf_type_skip_modifiers);
EXPORT_SYMBOL(change_pid);
EXPORT_SYMBOL(cond_compute_av);
EXPORT_SYMBOL(copy_to_kernel_nofault);
EXPORT_SYMBOL(current_is_single_threaded);
EXPORT_SYMBOL(ebitmap_cmp);
EXPORT_SYMBOL(ebitmap_contains);
EXPORT_SYMBOL(ebitmap_destroy);
EXPORT_SYMBOL(ebitmap_get_bit);
EXPORT_SYMBOL(ebitmap_set_bit);
EXPORT_SYMBOL(ext4_unregister_sysfs);
EXPORT_SYMBOL(__hashtab_insert);
EXPORT_SYMBOL(init_mm);
EXPORT_SYMBOL(kallsyms_lookup);
EXPORT_SYMBOL(kallsyms_lookup_name);
EXPORT_SYMBOL(kallsyms_lookup_size_offset);
EXPORT_SYMBOL(kallsyms_on_each_symbol);
EXPORT_SYMBOL(mls_compute_context_len);
EXPORT_SYMBOL(mls_context_to_sid);
EXPORT_SYMBOL(mls_sid_to_context);
EXPORT_SYMBOL(mntns_operations);
EXPORT_SYMBOL(ns_get_path);
EXPORT_SYMBOL(path_mount);
EXPORT_SYMBOL(path_umount);
EXPORT_SYMBOL(policydb_context_isvalid);
EXPORT_SYMBOL(policydb_destroy);
EXPORT_SYMBOL(policydb_filenametr_search);
EXPORT_SYMBOL(policydb_load_isids);
EXPORT_SYMBOL(policydb_read);
EXPORT_SYMBOL(policydb_write);
EXPORT_SYMBOL(seccomp_filter_release);
EXPORT_SYMBOL(security_bounded_transition);
EXPORT_SYMBOL(selinux_blob_sizes);
EXPORT_SYMBOL(selinux_state);
EXPORT_SYMBOL(selinux_status_update_policyload);
EXPORT_SYMBOL(selnl_notify_policyload);
EXPORT_SYMBOL(set_cred_ucounts);
EXPORT_SYMBOL(__set_fixmap);
EXPORT_SYMBOL(set_fs_pwd);
EXPORT_SYMBOL(sidtab_context_to_sid);
EXPORT_SYMBOL(sidtab_destroy);
EXPORT_SYMBOL(sidtab_search_entry);
EXPORT_SYMBOL(sidtab_sid2str_get);
EXPORT_SYMBOL(sidtab_sid2str_put);
EXPORT_SYMBOL(strncpy_from_user_nofault);
EXPORT_SYMBOL(symtab_insert);
EXPORT_SYMBOL(symtab_search);
EXPORT_SYMBOL(__tracepoint_sys_enter);

extern void fsnotify_destroy_group(void);
EXPORT_SYMBOL(fsnotify_destroy_group);

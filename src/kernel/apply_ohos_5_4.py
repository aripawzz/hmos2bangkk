#!/usr/bin/env python3
"""Apply OpenHarmony / HarmonyOS 5.x userspace patches to LineageOS sm6375 5.4 kernel."""
import os
import sys

K = sys.argv[1] if len(sys.argv) > 1 else "."


def write(rel, text):
    p = os.path.join(K, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w", newline="\n") as f:
        f.write(text)


def patch(rel, old, new):
    p = os.path.join(K, rel)
    with open(p, "r") as f:
        s = f.read()
    if new in s:
        print("already patched:", rel)
        return
    if old not in s:
        raise RuntimeError(f"pattern not found in {rel}:\n{old[:200]}")
    s = s.replace(old, new, 1)
    with open(p, "w", newline="\n") as f:
        f.write(s)
    print("patched:", rel)


# 1. vendor/ohos.config
write("arch/arm64/configs/vendor/ohos.config", """# HarmonyOS / OpenHarmony userspace on bangkk
CONFIG_ACCESS_TOKENID=y
CONFIG_BINDER_SENDER_INFO=y
# CONFIG_OHOS_DM_PARTNAME is not set
CONFIG_DM_UEVENT=y
CONFIG_BLK_DEV_DM=y
CONFIG_EROFS_FS=y
CONFIG_F2FS_FS=y
CONFIG_SECURITY_SELINUX_DEVELOP=y
# CONFIG_ANDROID_PARANOID_NETWORK is not set
CONFIG_PSTORE=y
CONFIG_PSTORE_CONSOLE=y
CONFIG_PSTORE_PMSG=y
CONFIG_PSTORE_RAM=y
CONFIG_DEVTMPFS=y
CONFIG_CGROUP_FREEZER=y
CONFIG_MEMCG=y
CONFIG_OHOS_BRINGUP_NOREBOOT=y
CONFIG_OHOS_BRINGUP_PERMISSIVE=y
CONFIG_ANDROID_BINDERFS=y
CONFIG_CGROUP_PIDS=y
CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"
CONFIG_OHOS_DRM_AUTH_ALL=y
CONFIG_OHOS_FS_EMU=y
CONFIG_TMPFS=y
CONFIG_OHOS_FSVERITY_STUB=y
CONFIG_PID_NS=y
CONFIG_USER_NS=y
CONFIG_IPC_NS=y
# CONFIG_PANIC_ON_SSR_NOTIF_TIMEOUT is not set
""")

# 2. drivers/ohos/Kconfig
write("drivers/ohos/Kconfig", """menu "OpenHarmony / HarmonyOS userspace support"

config OHOS_DM_PARTNAME
\tbool "Report device-mapper device names as PARTNAME in uevents"
\tdepends on BLK_DEV_DM=y
\tdefault n

config OHOS_BRINGUP_NOREBOOT
\tbool "Allow refusing HarmonyOS init 'panic' reboots (hmos.noreboot=1)"
\tdefault n

config OHOS_BRINGUP_PERMISSIVE
\tbool "Allow forcing SELinux permissive (hmos.permissive=1)"
\tdepends on SECURITY_SELINUX_DEVELOP
\tdefault n

config OHOS_DRM_AUTH_ALL
\tbool "Treat every DRM client as authenticated (HarmonyOS display HALs)"
\tdepends on DRM
\tdefault n

config OHOS_FS_EMU
\tbool "Emulate hmdfs/sharefs mounts with tmpfs + bind mounts"
\tdefault n

config OHOS_FSVERITY_STUB
\tbool "Accept fs-verity / code-sign enable ioctls as no-ops"
\tdefault n

endmenu
""")

# 3. drivers/accesstokenid/*
write("drivers/accesstokenid/Kconfig", """# SPDX-License-Identifier: GPL-2.0
config ACCESS_TOKENID
\tbool "Access task's token"
\tdefault n
""")

write("drivers/accesstokenid/Makefile", """# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_ACCESS_TOKENID)\t\t+= access_tokenid.o
""")

write("drivers/accesstokenid/access_tokenid.h", """/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _ACCESS_TOKEN_ID_H
#define _ACCESS_TOKEN_ID_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define ACCESS_TOKEN_ID_IOCTL_BASE\t'A'
#define MAX_PERM_GROUP_NUM 64

enum {
\tGET_TOKEN_ID = 1,
\tSET_TOKEN_ID,
\tGET_FTOKEN_ID,
\tSET_FTOKEN_ID,
\tADD_PERMISSIONS,
\tREMOVE_PERMISSIONS,
\tGET_PERMISSION,
\tSET_PERMISSION,
\tACCESS_TOKENID_MAX_NR
};

typedef struct {
\tunsigned int token_uniqueid : 20;
\tunsigned int res : 5;
\tunsigned int render_flag : 1;
\tunsigned int dlp_flag : 1;
\tunsigned int type : 2;
\tunsigned int version : 3;
} access_tokenid_inner;

typedef struct {
\tuint32_t token;
\tuint32_t op_code;
\tbool is_granted;
} ioctl_set_get_perm_data;

typedef struct {
\tuint32_t token;
\tuint32_t perm[MAX_PERM_GROUP_NUM];
} ioctl_add_perm_data;

struct token_perm_node {
\tioctl_add_perm_data perm_data;
\tstruct token_perm_node *left;
\tstruct token_perm_node *right;
};

#define ACCESS_TOKENID_GET_TOKENID _IOR(ACCESS_TOKEN_ID_IOCTL_BASE, GET_TOKEN_ID, unsigned long long)
#define ACCESS_TOKENID_SET_TOKENID _IOW(ACCESS_TOKEN_ID_IOCTL_BASE, SET_TOKEN_ID, unsigned long long)
#define ACCESS_TOKENID_GET_FTOKENID _IOR(ACCESS_TOKEN_ID_IOCTL_BASE, GET_FTOKEN_ID, unsigned long long)
#define ACCESS_TOKENID_SET_FTOKENID _IOW(ACCESS_TOKEN_ID_IOCTL_BASE, SET_FTOKEN_ID, unsigned long long)
#define ACCESS_TOKENID_ADD_PERMISSIONS _IOW(ACCESS_TOKEN_ID_IOCTL_BASE, ADD_PERMISSIONS, ioctl_add_perm_data)
#define ACCESS_TOKENID_REMOVE_PERMISSIONS _IOW(ACCESS_TOKEN_ID_IOCTL_BASE, REMOVE_PERMISSIONS, uint32_t)
#define ACCESS_TOKENID_GET_PERMISSION _IOW(ACCESS_TOKEN_ID_IOCTL_BASE, GET_PERMISSION, ioctl_set_get_perm_data)
#define ACCESS_TOKENID_SET_PERMISSION _IOW(ACCESS_TOKEN_ID_IOCTL_BASE, SET_PERMISSION, ioctl_set_get_perm_data)

#endif
""")

write("drivers/accesstokenid/access_tokenid.c", """// SPDX-License-Identifier: GPL-2.0
#define pr_fmt(fmt) "access_token_id: " fmt
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/rwlock.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/cred.h>
#include "access_tokenid.h"

DEFINE_RWLOCK(token_rwlock);
#define ACCESS_TOKEN_UID KUIDT_INIT(3020)
#ifndef NWEBSPAWN_UID
#define NWEBSPAWN_UID KUIDT_INIT(3081)
#endif
#define MAX_NODE_NUM 500
#define UINT32_T_BITS 32

static struct kmem_cache *g_cache = NULL;
static struct token_perm_node *g_token_perm_root = NULL;
static size_t g_total_node_num = 0;

int access_tokenid_get_tokenid(struct file *file, void __user *uarg)
{
\treturn copy_to_user(uarg, &current->token, sizeof(current->token)) ? -EFAULT : 0;
}

static bool check_permission_for_set_tokenid(struct file *file, unsigned long long tokenid)
{
\tkuid_t uid = current_uid();
\tstruct inode *inode = file->f_inode;
\taccess_tokenid_inner *tokenid_inner = (access_tokenid_inner *)&tokenid;
\tif (!inode) return false;
\tif (uid_eq(uid, GLOBAL_ROOT_UID) || uid_eq(uid, inode->i_uid)) return true;
\tif (uid_eq(uid, NWEBSPAWN_UID) && (tokenid_inner->render_flag == 1)) return true;
\treturn false;
}

int access_tokenid_set_tokenid(struct file *file, void __user *uarg)
{
\tunsigned long long tmp = 0;
\tif (copy_from_user(&tmp, uarg, sizeof(tmp))) return -EFAULT;
\tif (!check_permission_for_set_tokenid(file, tmp)) return -EPERM;
\tcurrent->token = tmp;
\treturn 0;
}

static bool check_permission_for_ftokenid(struct file *file)
{
\tint i;
\tstruct group_info *group_info;
\tkuid_t uid = current_uid();
\tstruct inode *inode = file->f_inode;
\tif (!inode) return false;
\tif (uid_eq(uid, GLOBAL_ROOT_UID)) return true;
\tgroup_info = get_current_groups();
\tfor (i = 0; i < group_info->ngroups; i++) {
\t\tif (gid_eq(group_info->gid[i], inode->i_gid)) {
\t\t\tput_group_info(group_info);
\t\t\treturn true;
\t\t}
\t}
\tput_group_info(group_info);
\treturn false;
}

int access_tokenid_get_ftokenid(struct file *file, void __user *uarg)
{
\tif (!check_permission_for_ftokenid(file)) return -EPERM;
\treturn copy_to_user(uarg, &current->ftoken, sizeof(current->ftoken)) ? -EFAULT : 0;
}

int access_tokenid_set_ftokenid(struct file *file, void __user *uarg)
{
\tunsigned long long tmp = 0;
\tif (!check_permission_for_ftokenid(file)) return -EPERM;
\tif (copy_from_user(&tmp, uarg, sizeof(tmp))) return -EFAULT;
\tcurrent->ftoken = tmp;
\treturn 0;
}

static bool check_permission_for_set_token_permission(void)
{
\treturn uid_eq(current_uid(), ACCESS_TOKEN_UID);
}

static void add_node_to_left_tree_tail(struct token_perm_node *root_node, struct token_perm_node *node)
{
\tstruct token_perm_node *cur = root_node;
\tif (!root_node || !node) return;
\twhile (cur->left) cur = cur->left;
\tcur->left = node;
}

static void find_node_by_token(struct token_perm_node *root_node, uint32_t token,
\tstruct token_perm_node **target_node, struct token_perm_node **parent_node)
{
\tstruct token_perm_node *cur = root_node;
\t*target_node = NULL; *parent_node = NULL;
\twhile (cur) {
\t\tif (cur->perm_data.token == token) { *target_node = cur; break; }
\t\t*parent_node = cur;
\t\tcur = (cur->perm_data.token > token) ? cur->left : cur->right;
\t}
}

static int add_node_to_tree(struct token_perm_node **root_node, struct token_perm_node *node)
{
\tstruct token_perm_node *target_node = NULL, *parent_node = NULL;
\tif (!root_node) return -EINVAL;
\tfind_node_by_token(*root_node, node->perm_data.token, &target_node, &parent_node);
\tif (target_node) { target_node->perm_data = node->perm_data; return 0; }
\tif (g_total_node_num >= MAX_NODE_NUM) return -EDQUOT;
\tif (!parent_node) *root_node = node;
\telse if (parent_node->perm_data.token > node->perm_data.token) parent_node->left = node;
\telse parent_node->right = node;
\tg_total_node_num++;
\treturn 1;
}

static struct token_perm_node *remove_node_by_token(struct token_perm_node **root_node, uint32_t token)
{
\tstruct token_perm_node *target_node = NULL, *parent_node = NULL, **new_addr;
\tif (!root_node) return NULL;
\tfind_node_by_token(*root_node, token, &target_node, &parent_node);
\tif (!target_node) return NULL;
\tnew_addr = !parent_node ? root_node : (parent_node->perm_data.token > token ? &parent_node->left : &parent_node->right);
\tif (target_node->right) {
\t\t*new_addr = target_node->right;
\t\tadd_node_to_left_tree_tail(target_node->right, target_node->left);
\t} else {
\t\t*new_addr = target_node->left;
\t}
\tg_total_node_num--;
\treturn target_node;
}

int access_tokenid_add_permission(struct file *file, void __user *uarg)
{
\tstruct token_perm_node *node;
\tint ret;
\tif (!check_permission_for_set_token_permission()) return -EPERM;
\tnode = kmem_cache_zalloc(g_cache, GFP_KERNEL);
\tif (!node) return -ENOMEM;
\tif (copy_from_user(&node->perm_data, uarg, sizeof(ioctl_add_perm_data))) { kmem_cache_free(g_cache, node); return -EFAULT; }
\twrite_lock(&token_rwlock);
\tret = add_node_to_tree(&g_token_perm_root, node);
\twrite_unlock(&token_rwlock);
\tif (ret <= 0) { kmem_cache_free(g_cache, node); return ret; }
\treturn 0;
}

int access_tokenid_remove_permission(struct file *file, void __user *uarg)
{
\tuint32_t token = 0;
\tstruct token_perm_node *target_node;
\tif (!check_permission_for_set_token_permission()) return -EPERM;
\tif (copy_from_user(&token, uarg, sizeof(token))) return -EFAULT;
\twrite_lock(&token_rwlock);
\ttarget_node = remove_node_by_token(&g_token_perm_root, token);
\tif (target_node) kmem_cache_free(g_cache, target_node);
\twrite_unlock(&token_rwlock);
\treturn 0;
}

int access_tokenid_set_permission(struct file *file, void __user *uarg)
{
\tioctl_set_get_perm_data d;
\tuint32_t idx, bit_idx;
\tstruct token_perm_node *t = NULL, *p = NULL;
\tif (!check_permission_for_set_token_permission()) return -EPERM;
\tif (copy_from_user(&d, uarg, sizeof(d))) return -EFAULT;
\tidx = d.op_code / UINT32_T_BITS;
\tif (idx >= MAX_PERM_GROUP_NUM) return -EINVAL;
\twrite_lock(&token_rwlock);
\tfind_node_by_token(g_token_perm_root, d.token, &t, &p);
\tif (!t) { write_unlock(&token_rwlock); return -ENODATA; }
\tbit_idx = d.op_code % UINT32_T_BITS;
\tif (d.is_granted) t->perm_data.perm[idx] |= 1U << bit_idx;
\telse t->perm_data.perm[idx] &= ~(1U << bit_idx);
\twrite_unlock(&token_rwlock);
\treturn 0;
}

int access_tokenid_get_permission(struct file *file, void __user *uarg)
{
\tioctl_set_get_perm_data d;
\tuint32_t idx, bit_idx;
\tstruct token_perm_node *t = NULL, *p = NULL;
\tint ret;
\tif (copy_from_user(&d, uarg, sizeof(d))) return -EFAULT;
\tidx = d.op_code / UINT32_T_BITS;
\tif (idx >= MAX_PERM_GROUP_NUM) return -EINVAL;
\tread_lock(&token_rwlock);
\tfind_node_by_token(g_token_perm_root, d.token, &t, &p);
\tif (!t) { read_unlock(&token_rwlock); return -ENODATA; }
\tbit_idx = d.op_code % UINT32_T_BITS;
\tret = (t->perm_data.perm[idx] & (1U << bit_idx)) >> bit_idx;
\tread_unlock(&token_rwlock);
\treturn ret;
}

typedef int (*access_token_id_func)(struct file *file, void __user *arg);
static access_token_id_func g_func_array[ACCESS_TOKENID_MAX_NR] = {
\tNULL, access_tokenid_get_tokenid, access_tokenid_set_tokenid,
\taccess_tokenid_get_ftokenid, access_tokenid_set_ftokenid,
\taccess_tokenid_add_permission, access_tokenid_remove_permission,
\taccess_tokenid_get_permission, access_tokenid_set_permission,
};

static long access_tokenid_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
\tvoid __user *uarg = (void __user *)arg;
\tunsigned int func_cmd = _IOC_NR(cmd);
\tif (!uarg || _IOC_TYPE(cmd) != ACCESS_TOKEN_ID_IOCTL_BASE || func_cmd >= ACCESS_TOKENID_MAX_NR)
\t\treturn -EINVAL;
\tif (g_func_array[func_cmd]) return (*g_func_array[func_cmd])(file, uarg);
\treturn -EINVAL;
}

static const struct file_operations access_tokenid_fops = {
\t.owner = THIS_MODULE,
\t.unlocked_ioctl = access_tokenid_ioctl,
\t.compat_ioctl = access_tokenid_ioctl,
};

static struct miscdevice access_tokenid_device = {
\t.minor = MISC_DYNAMIC_MINOR,
\t.name = "access_token_id",
\t.fops = &access_tokenid_fops,
};

static int access_tokenid_init_module(void)
{
\tint err = misc_register(&access_tokenid_device);
\tif (err < 0) return err;
\tg_cache = kmem_cache_create("access_token_node", sizeof(struct token_perm_node), 0, SLAB_HWCACHE_ALIGN, NULL);
\tif (!g_cache) return -ENOMEM;
\tpr_info("access_tokenid init success\\n");
\treturn 0;
}

static void access_tokenid_exit_module(void)
{
\tkmem_cache_destroy(g_cache);
\tmisc_deregister(&access_tokenid_device);
}

module_init(access_tokenid_init_module);
module_exit(access_tokenid_exit_module);
""")

# 4. Kconfig / Makefile hooks
patch("drivers/Kconfig",
      'source "drivers/android/Kconfig"',
      'source "drivers/android/Kconfig"\n\nsource "drivers/accesstokenid/Kconfig"\n\nsource "drivers/ohos/Kconfig"')
patch("drivers/Makefile",
      'obj-$(CONFIG_ANDROID)\t\t+= android/',
      'obj-$(CONFIG_ANDROID)\t\t+= android/\nobj-$(CONFIG_ACCESS_TOKENID)\t+= accesstokenid/')
patch("drivers/android/Kconfig",
      'config ANDROID_BINDER_IPC_SELFTEST',
      'config BINDER_SENDER_INFO\n\tbool "OpenHarmony: binder sender info ioctl"\n\tdepends on ANDROID_BINDER_IPC\n\tdefault n\n\nconfig ANDROID_BINDER_IPC_SELFTEST')

# 5. sched.h & fork.c
patch("include/linux/sched.h",
      '\trandomized_struct_fields_end',
      '#ifdef CONFIG_ACCESS_TOKENID\n\tu64\t\t\t\ttoken;\n\tu64\t\t\t\tftoken;\n#endif\n\trandomized_struct_fields_end')
patch("kernel/fork.c",
      '\taccount_kernel_stack(tsk, 1);',
      '#ifdef CONFIG_ACCESS_TOKENID\n\ttsk->token = orig->token;\n\ttsk->ftoken = 0;\n#endif\n\taccount_kernel_stack(tsk, 1);')

# 6. binder_internal.h, binder.h, binder.c
patch("include/uapi/linux/android/binder.h",
      '#define BINDER_SET_CONTEXT_MGR_EXT\t_IOW(\'b\', 13, struct flat_binder_object)',
      '#define BINDER_SET_CONTEXT_MGR_EXT\t_IOW(\'b\', 13, struct flat_binder_object)\n'
      'struct binder_feature_set { __u64 feature_set; };\n'
      'struct access_token { __u64 sender_tokenid; __u64 first_tokenid; __u64 reserved[2]; };\n'
      'struct binder_sender_info { struct access_token tokens; __u64 sender_pid_nr; };\n'
      '#define BINDER_FEATURE_SET\t_IOWR(\'b\', 30, struct binder_feature_set)\n'
      '#define BINDER_GET_ACCESS_TOKEN\t_IOWR(\'b\', 31, struct access_token)\n'
      '#define BINDER_GET_SENDER_INFO\t_IOWR(\'b\', 32, struct binder_sender_info)')

patch("drivers/android/binder_internal.h",
      '\tstruct task_struct *task;\n\tspinlock_t prio_lock;',
      '\tstruct task_struct *task;\n#ifdef CONFIG_ACCESS_TOKENID\n\tstruct access_token tokens;\n#endif\n#ifdef CONFIG_BINDER_SENDER_INFO\n\t__u64 sender_pid_nr;\n#endif\n\tspinlock_t prio_lock;')

patch("drivers/android/binder_internal.h",
      '\tstruct list_head fd_fixups;\n\tbinder_uintptr_t security_ctx;',
      '\tstruct list_head fd_fixups;\n\tbinder_uintptr_t security_ctx;\n#ifdef CONFIG_ACCESS_TOKENID\n\tu64 sender_tokenid;\n\tu64 first_tokenid;\n#endif\n\tpid_t async_from_pid;\n\tpid_t async_from_tid;')

patch("drivers/android/binder.c",
      't->sender_euid = task_euid(proc->tsk);',
      'if (!reply && (tr->flags & TF_ONE_WAY)) {\n\t\tt->async_from_pid = current->tgid;\n\t\tt->async_from_tid = current->pid;\n\t}\n\tt->sender_euid = task_euid(proc->tsk);\n#ifdef CONFIG_ACCESS_TOKENID\n\tt->sender_tokenid = current->token;\n\tt->first_tokenid = current->ftoken;\n#endif')

patch("drivers/android/binder.c",
      '\t\t\ttrd->sender_pid =\n\t\t\t\ttask_tgid_nr_ns(sender,\n\t\t\t\t\t\ttask_active_pid_ns(current));\n\t\t} else {\n\t\t\ttrd->sender_pid = 0;\n\t\t}',
      '\t\t\ttrd->sender_pid =\n\t\t\t\ttask_tgid_nr_ns(sender,\n\t\t\t\t\t\ttask_active_pid_ns(current));\n#ifdef CONFIG_BINDER_SENDER_INFO\n\t\t\tbinder_inner_proc_lock(thread->proc);\n\t\t\tthread->sender_pid_nr = task_tgid_nr(sender);\n\t\t\tbinder_inner_proc_unlock(thread->proc);\n#endif\n\t\t} else {\n\t\t\ttrd->sender_pid = t->async_from_pid;\n#ifdef CONFIG_BINDER_SENDER_INFO\n\t\t\tbinder_inner_proc_lock(thread->proc);\n\t\t\tthread->sender_pid_nr = t->async_from_pid;\n\t\t\tbinder_inner_proc_unlock(thread->proc);\n#endif\n\t\t}')

patch("drivers/android/binder.c",
      '\t\tt->buffer->allow_user_free = 1;',
      '\t\tt->buffer->allow_user_free = 1;\n#ifdef CONFIG_ACCESS_TOKENID\n\t\tbinder_inner_proc_lock(thread->proc);\n\t\tthread->tokens.sender_tokenid = t->sender_tokenid;\n\t\tthread->tokens.first_tokenid = t->first_tokenid;\n\t\tbinder_inner_proc_unlock(thread->proc);\n#endif')

patch("drivers/android/binder.c",
      '\tcase BINDER_GET_NODE_INFO_FOR_REF: {',
      '''#ifdef CONFIG_ACCESS_TOKENID
#define ENABLE_ACCESS_TOKENID 1
#else
#define ENABLE_ACCESS_TOKENID 0
#endif
#ifdef CONFIG_BINDER_SENDER_INFO
#define ENABLE_BINDER_SENDER_INFO 1
#else
#define ENABLE_BINDER_SENDER_INFO 0
#endif
#define BINDER_CURRENT_FEATURE_SET ((ENABLE_ACCESS_TOKENID << 0) | (ENABLE_BINDER_SENDER_INFO << 2))
	case BINDER_FEATURE_SET: {
		struct binder_feature_set __user *features = ubuf;
		if (size != sizeof(struct binder_feature_set)) { ret = -EINVAL; goto err; }
		if (put_user((__u64)BINDER_CURRENT_FEATURE_SET, &features->feature_set)) { ret = -EFAULT; goto err; }
		break;
	}
#ifdef CONFIG_ACCESS_TOKENID
	case BINDER_GET_ACCESS_TOKEN: {
		struct access_token __user *tokens = ubuf;
		u64 token, ftoken;
		if (size != sizeof(struct access_token)) { ret = -EINVAL; goto err; }
		binder_inner_proc_lock(proc);
		token = thread->tokens.sender_tokenid;
		ftoken = thread->tokens.first_tokenid;
		binder_inner_proc_unlock(proc);
		if (put_user(token, &tokens->sender_tokenid) || put_user(ftoken, &tokens->first_tokenid)) { ret = -EFAULT; goto err; }
		break;
	}
#endif
#ifdef CONFIG_BINDER_SENDER_INFO
	case BINDER_GET_SENDER_INFO: {
		struct binder_sender_info __user *sender = ubuf;
		u64 token = 0, ftoken = 0, sender_pid_nr;
		if (size != sizeof(struct binder_sender_info)) { ret = -EINVAL; goto err; }
		binder_inner_proc_lock(proc);
#ifdef CONFIG_ACCESS_TOKENID
		token = thread->tokens.sender_tokenid;
		ftoken = thread->tokens.first_tokenid;
#endif
		sender_pid_nr = thread->sender_pid_nr;
		binder_inner_proc_unlock(proc);
		if (put_user(token, &sender->tokens.sender_tokenid) || put_user(ftoken, &sender->tokens.first_tokenid) ||
		    put_user(sender_pid_nr, &sender->sender_pid_nr)) { ret = -EFAULT; goto err; }
		break;
	}
#endif
	case BINDER_GET_NODE_INFO_FOR_REF: {''')

patch("drivers/android/binder.c",
      '\tif (!IS_ENABLED(CONFIG_ANDROID_BINDERFS) &&\n\t    strcmp(binder_devices_param, "") != 0) {',
      '\tif (strcmp(binder_devices_param, "") != 0) {')

# 7. DRM auth & master
patch("drivers/gpu/drm/drm_file.c",
      '\tfile->authenticated = capable(CAP_SYS_ADMIN);',
      '\tfile->authenticated = capable(CAP_SYS_ADMIN);\n#ifdef CONFIG_OHOS_DRM_AUTH_ALL\n\tfile->authenticated = 1;\n#endif')
patch("drivers/gpu/drm/drm_ioctl.c",
      '\tDRM_IOCTL_DEF(DRM_IOCTL_SET_MASTER, drm_setmaster_ioctl, DRM_ROOT_ONLY),\n'
      '\tDRM_IOCTL_DEF(DRM_IOCTL_DROP_MASTER, drm_dropmaster_ioctl, DRM_ROOT_ONLY),',
      '#ifdef CONFIG_OHOS_DRM_AUTH_ALL\n'
      '\tDRM_IOCTL_DEF(DRM_IOCTL_SET_MASTER, drm_setmaster_ioctl, 0),\n'
      '\tDRM_IOCTL_DEF(DRM_IOCTL_DROP_MASTER, drm_dropmaster_ioctl, 0),\n'
      '#else\n'
      '\tDRM_IOCTL_DEF(DRM_IOCTL_SET_MASTER, drm_setmaster_ioctl, DRM_ROOT_ONLY),\n'
      '\tDRM_IOCTL_DEF(DRM_IOCTL_DROP_MASTER, drm_dropmaster_ioctl, DRM_ROOT_ONLY),\n'
      '#endif')

# 8. reboot / sysrq / selinuxfs / ssr
patch("drivers/tty/sysrq.c",
      '\t\tif (get_user(c, buf))\n\t\t\treturn -EFAULT;\n\t\t__handle_sysrq(c, false);',
      '\t\tif (get_user(c, buf))\n\t\t\treturn -EFAULT;\n#ifdef CONFIG_OHOS_BRINGUP_NOREBOOT\n\t\t{\n\t\t\textern bool hmos_noreboot;\n\t\t\tif (hmos_noreboot && (c == \'c\' || c == \'b\' || c == \'o\')) {\n\t\t\t\tpr_emerg("hmos: refusing sysrq \'%c\' from %s[%d] (hmos.noreboot=1)\\n", c, current->comm, task_pid_nr(current));\n\t\t\t\treturn count;\n\t\t\t}\n\t\t}\n#endif\n\t\t__handle_sysrq(c, false);')

patch("kernel/reboot.c",
      'DEFINE_MUTEX(system_transition_mutex);',
      'DEFINE_MUTEX(system_transition_mutex);\n#ifdef CONFIG_OHOS_BRINGUP_NOREBOOT\nbool hmos_noreboot;\nstatic int __init hmos_noreboot_setup(char *str) { hmos_noreboot = (str && *str == \'1\'); return 1; }\n__setup("hmos.noreboot=", hmos_noreboot_setup);\n#endif')

patch("kernel/reboot.c",
      '\tcase LINUX_REBOOT_CMD_POWER_OFF:\n\t\tkernel_power_off();',
      '\tcase LINUX_REBOOT_CMD_POWER_OFF:\n\t\tpr_emerg("hmos: power off requested by %s[%d]\\n", current->comm, task_pid_nr(current));\n\t\tkernel_power_off();')

patch("kernel/reboot.c",
      '\t\tbuffer[sizeof(buffer) - 1] = \'\\0\';\n\n\t\tkernel_restart(buffer);',
      '\t\tbuffer[sizeof(buffer) - 1] = \'\\0\';\n#ifdef CONFIG_OHOS_BRINGUP_NOREBOOT\n\t\tif (hmos_noreboot && strstr(buffer, "panic")) {\n\t\t\tpr_emerg("hmos: refusing reboot(\\"panic\\") from %s[%d] (hmos.noreboot=1)\\n", current->comm, task_pid_nr(current));\n\t\t\tret = -EPERM;\n\t\t\tbreak;\n\t\t}\n#endif\n\t\tpr_emerg("hmos: reboot(\\"%s\\") requested by %s[%d]\\n", buffer, current->comm, task_pid_nr(current));\n\t\tif (!strncmp(buffer, "shutdown", 8) || !strncmp(buffer, "poweroff", 8)) {\n\t\t\tkernel_power_off();\n\t\t\tdo_exit(0);\n\t\t}\n\t\tkernel_restart(buffer);')

patch("security/selinux/selinuxfs.c",
      '#ifdef CONFIG_SECURITY_SELINUX_DEVELOP\nstatic ssize_t sel_write_enforce(',
      '#ifdef CONFIG_SECURITY_SELINUX_DEVELOP\n#ifdef CONFIG_OHOS_BRINGUP_PERMISSIVE\nstatic bool hmos_force_permissive;\nstatic int __init hmos_permissive_setup(char *str) { hmos_force_permissive = (str && *str == \'1\'); return 1; }\n__setup("hmos.permissive=", hmos_permissive_setup);\n#endif\nstatic ssize_t sel_write_enforce(')

patch("security/selinux/selinuxfs.c",
      '\tnew_value = !!new_value;\n\n\told_value = enforcing_enabled(state);',
      '\tnew_value = !!new_value;\n#ifdef CONFIG_OHOS_BRINGUP_PERMISSIVE\n\tif (hmos_force_permissive && new_value) {\n\t\tpr_warn("hmos: ignoring setenforce 1 from %s (hmos.permissive=1)\\n", current->comm);\n\t\tnew_value = 0;\n\t}\n#endif\n\told_value = enforcing_enabled(state);')

patch("drivers/soc/qcom/msm_subsystem_restart.c",
      '\t\t} else {\n\t\t\tpanic("Subsystem %s crashed during SSR!", name);\n\t\t}',
      '\t\t} else {\n#ifdef CONFIG_OHOS_BRINGUP_NOREBOOT\n\t\t\textern bool hmos_noreboot;\n\t\t\tif (hmos_noreboot) {\n\t\t\t\tpr_err("subsys-restart: %s crashed during SSR (hmos.noreboot: not panicking)\\n", name);\n\t\t\t\tspin_unlock_irqrestore(&track->s_lock, flags);\n\t\t\t\treturn;\n\t\t\t}\n#endif\n\t\t\tpanic("Subsystem %s crashed during SSR!", name);\n\t\t}')

# 9. firmware search paths
patch("drivers/base/firmware_loader/main.c",
      'static const char * const fw_path[] = {\n\tfw_path_para,',
      'static const char * const fw_path[] = {\n\tfw_path_para,\n\t"/vendor/firmware_mnt/image",\n\t"/vendor/dsp",')

# 10. fs-verity stub & hmdfs/sharefs emulation
patch("fs/ioctl.c",
      'int do_vfs_ioctl(struct file *filp, unsigned int fd, unsigned int cmd,\n\t     unsigned long arg)\n{\n\tint error = 0;\n\tint __user *argp = (int __user *)arg;\n\tstruct inode *inode = file_inode(filp);',
      'int do_vfs_ioctl(struct file *filp, unsigned int fd, unsigned int cmd,\n\t     unsigned long arg)\n{\n\tint error = 0;\n\tint __user *argp = (int __user *)arg;\n\tstruct inode *inode = file_inode(filp);\n\n#ifdef CONFIG_OHOS_FSVERITY_STUB\n\tif (_IOC_TYPE(cmd) == \'f\' && _IOC_DIR(cmd) == _IOC_WRITE &&\n\t    (_IOC_NR(cmd) == 133 || _IOC_NR(cmd) == 200) && S_ISREG(inode->i_mode))\n\t\treturn 0;\n\tif (cmd == FS_IOC_GETFLAGS && S_ISREG(inode->i_mode)) {\n\t\tunsigned int flags;\n\t\terror = vfs_ioctl(filp, cmd, arg);\n\t\tif (!error && !get_user(flags, (unsigned int __user *)argp))\n\t\t\terror = put_user(flags | 0x00100000, (unsigned int __user *)argp);\n\t\treturn error;\n\t}\n#endif')

patch("fs/namespace.c",
      'int ksys_mount(const char __user *dev_name, const char __user *dir_name,',
      '''#ifdef CONFIG_OHOS_FS_EMU
static long ohos_fs_emu_mount(const char *dev, const char __user *udir,
\t\t\t      const char *type, unsigned long flags)
{
\tstatic const char * const views[] = { "device_view/local", "merge_view", "cloud_merge_view" };
\tchar *dir, *p, *opts;
\tmm_segment_t old_fs;
\tlong ret;
\tint i;
\tdir = strndup_user(udir, PATH_MAX);
\tif (IS_ERR(dir)) return PTR_ERR(dir);
\tp = kmalloc(PATH_MAX, GFP_KERNEL);
\tif (!p) { kfree(dir); return -ENOMEM; }
\told_fs = get_fs();
\tset_fs(KERNEL_DS);
\tif (!strcmp(type, "sharefs")) {
\t\tret = do_mount(dev, (const char __user *)dir, NULL, MS_BIND, NULL);
\t\tgoto out;
\t}
\topts = (char *)get_zeroed_page(GFP_KERNEL);
\tif (!opts) { ret = -ENOMEM; goto out; }
\tstrlcpy(opts, "mode=0711", PAGE_SIZE);
\tret = do_mount("hmdfs", (const char __user *)dir, "tmpfs", flags & (MS_NOSUID | MS_NODEV | MS_NOEXEC), opts);
\tfree_page((unsigned long)opts);
\tif (ret) goto out;
\tsnprintf(p, PATH_MAX, "%s/device_view", dir);
\tksys_mkdir((const char __user *)p, 0711);
\tfor (i = 0; i < ARRAY_SIZE(views); i++) {
\t\tsnprintf(p, PATH_MAX, "%s/%s", dir, views[i]);
\t\tksys_mkdir((const char __user *)p, 0711);
\t\tret = do_mount(dev, (const char __user *)p, NULL, MS_BIND, NULL);
\t\tif (ret) break;
\t}
out:
\tset_fs(old_fs);
\tkfree(p);
\tkfree(dir);
\treturn ret;
}
#endif

int ksys_mount(const char __user *dev_name, const char __user *dir_name,''')

patch("fs/namespace.c",
      '\tret = do_mount(kernel_dev, dir_name, kernel_type, flags, options);',
      '#ifdef CONFIG_OHOS_FS_EMU\n'
      '\tif (kernel_type && kernel_dev && !(flags & (MS_REMOUNT | MS_BIND)) &&\n'
      '\t    (!strcmp(kernel_type, "hmdfs") || !strcmp(kernel_type, "sharefs"))) {\n'
      '\t\tret = ohos_fs_emu_mount(kernel_dev, dir_name, kernel_type, flags);\n'
      '\t} else {\n'
      '\t\tif ((flags & MS_BIND) && !(flags & MS_REC) && kernel_dev &&\n'
      '\t\t    strstr(kernel_dev, "/device_view"))\n'
      '\t\t\tflags |= MS_REC;\n'
      '\t\tret = do_mount(kernel_dev, dir_name, kernel_type, flags, options);\n'
      '\t}\n'
      '#else\n'
      '\tret = do_mount(kernel_dev, dir_name, kernel_type, flags, options);\n'
      '#endif')

# 11. memcg hyperhold/zswapd files
patch("include/linux/memcontrol.h",
      'struct mem_cgroup {\n\tstruct cgroup_subsys_state css;',
      '#define HMOS_MEMCG_NVALS 24\nstruct mem_cgroup {\n\tstruct cgroup_subsys_state css;\n\tchar hmos_name[64];\n\tu64 hmos_vals[HMOS_MEMCG_NVALS];')

patch("mm/memcontrol.c",
      'static struct cftype mem_cgroup_legacy_files[] = {',
      '''static int hmos_memcg_name_show(struct seq_file *m, void *v)
{
\tstruct mem_cgroup *memcg = mem_cgroup_from_css(seq_css(m));
\tseq_printf(m, "%s\\n", memcg->hmos_name);
\treturn 0;
}
static ssize_t hmos_memcg_name_write(struct kernfs_open_file *of, char *buf, size_t nbytes, loff_t off)
{
\tstruct mem_cgroup *memcg = mem_cgroup_from_css(of_css(of));
\tstrlcpy(memcg->hmos_name, strstrip(buf), sizeof(memcg->hmos_name));
\treturn nbytes;
}
static int hmos_memcg_val_show(struct seq_file *m, void *v)
{
\tstruct mem_cgroup *memcg = mem_cgroup_from_css(seq_css(m));
\tunsigned int i = seq_cft(m)->private;
\tseq_printf(m, "%llu\\n", i < HMOS_MEMCG_NVALS ? memcg->hmos_vals[i] : 0);
\treturn 0;
}
static ssize_t hmos_memcg_val_write(struct kernfs_open_file *of, char *buf, size_t nbytes, loff_t off)
{
\tstruct mem_cgroup *memcg = mem_cgroup_from_css(of_css(of));
\tunsigned int i = of_cft(of)->private;
\tunsigned long long v = 0;
\tif (sscanf(strstrip(buf), "%llu", &v) < 1) v = 0;
\tif (i < HMOS_MEMCG_NVALS) memcg->hmos_vals[i] = v;
\treturn nbytes;
}
static int hmos_memcg_info_show(struct seq_file *m, void *v)
{
\tstruct mem_cgroup *memcg = mem_cgroup_from_css(seq_css(m));
\tseq_printf(m, "memcg score: %llu\\nmemcg ub_mem2zram_ratio: %llu\\nmemcg ub_zram2ufs_ratio: %llu\\nmemcg refault_threshold: %llu\\n",
\t\tmemcg->hmos_vals[0], memcg->hmos_vals[1], memcg->hmos_vals[2], memcg->hmos_vals[3]);
\treturn 0;
}
#define HMOS_MEMCG_VAL(n, idx) { .name = n, .private = idx, .seq_show = hmos_memcg_val_show, .write = hmos_memcg_val_write }
static struct cftype hmos_memcg_files[] = {
\t{ .name = "name", .seq_show = hmos_memcg_name_show, .write = hmos_memcg_name_write },
\tHMOS_MEMCG_VAL("app_score", 0), HMOS_MEMCG_VAL("ub_ufs2zram_ratio", 4),
\tHMOS_MEMCG_VAL("force_swapin", 5), HMOS_MEMCG_VAL("force_swapout", 6),
\tHMOS_MEMCG_VAL("force_shrink_all", 7), HMOS_MEMCG_VAL("force_shrink_anon", 8),
\tHMOS_MEMCG_VAL("force_shrink_purgeable_bysize", 9), HMOS_MEMCG_VAL("force_soft_limit_reclaim", 10),
\tHMOS_MEMCG_VAL("gpu_reclaimed", 11), HMOS_MEMCG_VAL("soft_limit_param", 12),
\tHMOS_MEMCG_VAL("swap_full_ratio", 13), HMOS_MEMCG_VAL("zram_wm_ratio", 14),
\tHMOS_MEMCG_VAL("zswapd_memcgs_param", 15), HMOS_MEMCG_VAL("avail_buffers", 16),
\tHMOS_MEMCG_VAL("zswapd_pressure", 17), HMOS_MEMCG_VAL("zswapd_presure_show", 18),
\tHMOS_MEMCG_VAL("psi_health_info", 19), HMOS_MEMCG_VAL("eswap_info", 20),
\tHMOS_MEMCG_VAL("space_info", 21), HMOS_MEMCG_VAL("total_info_per_app", 22),
\tHMOS_MEMCG_VAL("zswapd_max_reclaim_size", 23),
\t{ .name = "zswapd_single_memcg_param", .seq_show = hmos_memcg_info_show, .write = hmos_memcg_val_write, .private = 1 },
\t{ }
};

static struct cftype mem_cgroup_legacy_files[] = {''')

patch("mm/memcontrol.c",
      'static int __init mem_cgroup_init(void)\n{\n\tint cpu, node;',
      'static int __init mem_cgroup_init(void)\n{\n\tint cpu, node;\n\tif (!mem_cgroup_disabled()) WARN_ON(cgroup_add_legacy_cftypes(&memory_cgrp_subsys, hmos_memcg_files));')

# FocalTech touchscreen registers BTN_TRIGGER_HAPPY1/2 (0x2c0/0x2c1) for FOD;
# HarmonyOS MmiLibudev tags >=0x2c0 as ID_INPUT_JOYSTICK and evdev_configure_device
# then turns the touchscreen into a joystick instead of a touch device.
patch("drivers/input/touchscreen/focaltech_touch_v3/focaltech_core.c",
      '#ifdef FOCALTECH_SENSOR_EN\n    input_set_capability(input_dev, EV_KEY, BTN_TRIGGER_HAPPY1);\n    input_set_capability(input_dev, EV_KEY, BTN_TRIGGER_HAPPY2);\n#endif',
      '#if defined(FOCALTECH_SENSOR_EN) && 0 /* disabled for OHOS MmiLibudev */\n    input_set_capability(input_dev, EV_KEY, BTN_TRIGGER_HAPPY1);\n    input_set_capability(input_dev, EV_KEY, BTN_TRIGGER_HAPPY2);\n#endif')

# WiFi (Adrastea / WCN3990 on bangkk): there is no Android cnss-daemon in OHOS userspace
# to push bdwlan over netlink/QMI, so download the board data file directly from
# /vendor/firmware_mnt/image/ and send QMI_WLFW_CAL_REPORT_REQ_V01 in icnss2.
patch("drivers/soc/qcom/icnss2/qmi.h",
      'int icnss_wlfw_bdf_dnld_send_sync(struct icnss_priv *priv, u32 bdf_type)\n{\n\treturn 0;\n}',
      'int icnss_wlfw_bdf_dnld_send_sync(struct icnss_priv *priv, u32 bdf_type)\n{\n\treturn 0;\n}\n'
      'static inline int icnss_bangkk_download_bdf(struct icnss_priv *priv)\n{\n\treturn 0;\n}')

patch("drivers/soc/qcom/icnss2/qmi.h",
      'int icnss_wlfw_bdf_dnld_send_sync(struct icnss_priv *priv, u32 bdf_type);',
      'int icnss_wlfw_bdf_dnld_send_sync(struct icnss_priv *priv, u32 bdf_type);\n'
      'int icnss_bangkk_download_bdf(struct icnss_priv *priv);')

patch("drivers/soc/qcom/icnss2/qmi.c",
      'int icnss_wlfw_bdf_dnld_send_sync(struct icnss_priv *priv, u32 bdf_type)',
      'static int bangkk_send_bdf(struct icnss_priv *priv, const char *filename, u32 bdf_type)\n'
      '{\n'
      '\tstruct wlfw_bdf_download_req_msg_v01 *req = NULL;\n'
      '\tstruct wlfw_bdf_download_resp_msg_v01 *resp = NULL;\n'
      '\tconst struct firmware *fw_entry = NULL;\n'
      '\tstruct qmi_txn txn;\n'
      '\tconst u8 *temp;\n'
      '\tunsigned int remaining, seg_id = 0;\n'
      '\tint ret;\n'
      '\n'
      '\tret = request_firmware_direct(&fw_entry, filename, &priv->pdev->dev);\n'
      '\tif (ret)\n'
      '\t\treturn ret;\n'
      '\n'
      '\treq = kzalloc(sizeof(*req), GFP_KERNEL);\n'
      '\tresp = kzalloc(sizeof(*resp), GFP_KERNEL);\n'
      '\tif (!req || !resp) {\n'
      '\t\tret = -ENOMEM;\n'
      '\t\tgoto out;\n'
      '\t}\n'
      '\n'
      '\ttemp = fw_entry->data;\n'
      '\tremaining = fw_entry->size;\n'
      '\tpr_info("icnss2: bangkk downloading %s (%u bytes)\\n", filename, remaining);\n'
      '\n'
      '\twhile (remaining) {\n'
      '\t\tmemset(req, 0, sizeof(*req));\n'
      '\t\tmemset(resp, 0, sizeof(*resp));\n'
      '\t\treq->valid = 1;\n'
      '\t\treq->file_id_valid = 1;\n'
      '\t\treq->file_id = priv->board_id;\n'
      '\t\treq->total_size_valid = 1;\n'
      '\t\treq->total_size = fw_entry->size;\n'
      '\t\treq->seg_id_valid = 1;\n'
      '\t\treq->seg_id = seg_id++;\n'
      '\t\treq->data_valid = 1;\n'
      '\t\treq->end_valid = 1;\n'
      '\t\treq->bdf_type_valid = 1;\n'
      '\t\treq->bdf_type = bdf_type;\n'
      '\t\tif (remaining > QMI_WLFW_MAX_DATA_SIZE_V01) {\n'
      '\t\t\treq->data_len = QMI_WLFW_MAX_DATA_SIZE_V01;\n'
      '\t\t} else {\n'
      '\t\t\treq->data_len = remaining;\n'
      '\t\t\treq->end = 1;\n'
      '\t\t}\n'
      '\t\tmemcpy(req->data, temp, req->data_len);\n'
      '\n'
      '\t\tret = qmi_txn_init(&priv->qmi, &txn,\n'
      '\t\t\t\t   wlfw_bdf_download_resp_msg_v01_ei, resp);\n'
      '\t\tif (ret < 0)\n'
      '\t\t\tgoto out;\n'
      '\t\tret = qmi_send_request(&priv->qmi, NULL, &txn,\n'
      '\t\t\t\t       QMI_WLFW_BDF_DOWNLOAD_REQ_V01,\n'
      '\t\t\t\t       WLFW_BDF_DOWNLOAD_REQ_MSG_V01_MAX_MSG_LEN,\n'
      '\t\t\t\t       wlfw_bdf_download_req_msg_v01_ei, req);\n'
      '\t\tif (ret < 0) {\n'
      '\t\t\tqmi_txn_cancel(&txn);\n'
      '\t\t\tgoto out;\n'
      '\t\t}\n'
      '\t\tret = qmi_txn_wait(&txn, priv->ctrl_params.qmi_timeout);\n'
      '\t\tif (ret < 0)\n'
      '\t\t\tgoto out;\n'
      '\t\tif (resp->resp.result != QMI_RESULT_SUCCESS_V01) {\n'
      '\t\t\tpr_err("icnss2: bangkk BDF %s QMI err result=%d err=%d\\n",\n'
      '\t\t\t       filename, resp->resp.result, resp->resp.error);\n'
      '\t\t\tret = -EIO;\n'
      '\t\t\tgoto out;\n'
      '\t\t}\n'
      '\t\tremaining -= req->data_len;\n'
      '\t\ttemp += req->data_len;\n'
      '\t}\n'
      '\tret = 0;\n'
      'out:\n'
      '\trelease_firmware(fw_entry);\n'
      '\tkfree(req);\n'
      '\tkfree(resp);\n'
      '\treturn ret;\n'
      '}\n\n'
      'static int bangkk_send_cal_report(struct icnss_priv *priv)\n'
      '{\n'
      '\tstruct wlfw_cal_report_req_msg_v01 *req;\n'
      '\tstruct wlfw_cal_report_resp_msg_v01 *resp;\n'
      '\tstruct qmi_txn txn;\n'
      '\tint ret;\n'
      '\n'
      '\treq = kzalloc(sizeof(*req), GFP_KERNEL);\n'
      '\tresp = kzalloc(sizeof(*resp), GFP_KERNEL);\n'
      '\tif (!req || !resp) {\n'
      '\t\tkfree(req);\n'
      '\t\tkfree(resp);\n'
      '\t\treturn -ENOMEM;\n'
      '\t}\n'
      '\tret = qmi_txn_init(&priv->qmi, &txn,\n'
      '\t\t\t   wlfw_cal_report_resp_msg_v01_ei, resp);\n'
      '\tif (ret < 0)\n'
      '\t\tgoto out;\n'
      '\tret = qmi_send_request(&priv->qmi, NULL, &txn,\n'
      '\t\t\t       QMI_WLFW_CAL_REPORT_REQ_V01,\n'
      '\t\t\t       WLFW_CAL_REPORT_REQ_MSG_V01_MAX_MSG_LEN,\n'
      '\t\t\t       wlfw_cal_report_req_msg_v01_ei, req);\n'
      '\tif (ret < 0) {\n'
      '\t\tqmi_txn_cancel(&txn);\n'
      '\t\tgoto out;\n'
      '\t}\n'
      '\tret = qmi_txn_wait(&txn, priv->ctrl_params.qmi_timeout);\n'
      '\tif (ret < 0)\n'
      '\t\tgoto out;\n'
      '\tif (resp->resp.result != QMI_RESULT_SUCCESS_V01) {\n'
      '\t\tpr_err("icnss2: bangkk cal_report QMI err result=%d err=%d\\n",\n'
      '\t\t       resp->resp.result, resp->resp.error);\n'
      '\t\tret = -EIO;\n'
      '\t} else {\n'
      '\t\tpr_info("icnss2: bangkk cal_report ok\\n");\n'
      '\t\tret = 0;\n'
      '\t}\n'
      'out:\n'
      '\tkfree(req);\n'
      '\tkfree(resp);\n'
      '\treturn ret;\n'
      '}\n\n'
      'int icnss_bangkk_download_bdf(struct icnss_priv *priv)\n'
      '{\n'
      '\tchar cand[4][48];\n'
      '\tint i, n = 0, ret = -ENOENT;\n'
      '\n'
      '\tsnprintf(cand[n++], 48, "bdwlan_bangkk_ipa.bin");\n'
      '\tif (priv->board_id > 0xff)\n'
      '\t\tsnprintf(cand[n++], 48, "bdwlan.%03x", priv->board_id);\n'
      '\tsnprintf(cand[n++], 48, "bdwlan.b%02x", priv->board_id & 0xff);\n'
      '\tsnprintf(cand[n++], 48, "bdwlan.bin");\n'
      '\n'
      '\tfor (i = 0; i < n; i++) {\n'
      '\t\tret = bangkk_send_bdf(priv, cand[i], ICNSS_BDF_BIN);\n'
      '\t\tif (ret == 0)\n'
      '\t\t\tbreak;\n'
      '\t}\n'
      '\tif (ret) {\n'
      '\t\tpr_err("icnss2: bangkk no BDF loaded (board_id=0x%x ret=%d)\\n",\n'
      '\t\t       priv->board_id, ret);\n'
      '\t\treturn ret;\n'
      '\t}\n'
      '\treturn bangkk_send_cal_report(priv);\n'
      '}\n\n'
      'int icnss_wlfw_bdf_dnld_send_sync(struct icnss_priv *priv, u32 bdf_type)')

patch("drivers/soc/qcom/icnss2/main.c",
      '\tif (priv->device_id == ADRASTEA_DEVICE_ID) {\n\t\twlfw_dynamic_feature_mask_send_sync_msg(priv,\n\t\t\t\t\t\t\tdynamic_feature_mask);\n\t}',
      '\tif (priv->device_id == ADRASTEA_DEVICE_ID) {\n\t\ticnss_bangkk_download_bdf(priv);\n\t\twlfw_dynamic_feature_mask_send_sync_msg(priv,\n\t\t\t\t\t\t\tdynamic_feature_mask);\n\t}')

# KGSL: Mesa OHOS backend destroys back-buffer images via IOCTL_KGSL_GPUMEM_FREE_ID right
# after eglSwapBuffers while CCU / IB commands in the same process still reference the BO,
# triggering 300+ GPU PAGE FAULT (premature free) events in kmsg. Defer immediate BO frees
# to the latest unretired timestamp of any context owned by the same process.
patch("drivers/gpu/msm/kgsl.c",
      'long kgsl_ioctl_sharedmem_free(struct kgsl_device_private *dev_priv,\n'
      '\t\t\t\t\tunsigned int cmd, void *data)\n'
      '{\n'
      '\tstruct kgsl_sharedmem_free *param = data;\n'
      '\tstruct kgsl_process_private *private = dev_priv->process_priv;\n'
      '\tstruct kgsl_mem_entry *entry;\n'
      '\tlong ret;\n\n'
      '\tentry = kgsl_sharedmem_find(private, (uint64_t) param->gpuaddr);\n'
      '\tif (entry == NULL)\n'
      '\t\treturn -EINVAL;\n\n'
      '\tret = gpumem_free_entry(entry);\n'
      '\tkgsl_mem_entry_put(entry);\n\n'
      '\treturn ret;\n'
      '}\n\n'
      'long kgsl_ioctl_gpumem_free_id(struct kgsl_device_private *dev_priv,\n'
      '\t\t\t\t\tunsigned int cmd, void *data)\n'
      '{\n'
      '\tstruct kgsl_gpumem_free_id *param = data;\n'
      '\tstruct kgsl_process_private *private = dev_priv->process_priv;\n'
      '\tstruct kgsl_mem_entry *entry;\n'
      '\tlong ret;\n\n'
      '\tentry = kgsl_sharedmem_find_id(private, param->id);\n'
      '\tif (entry == NULL)\n'
      '\t\treturn -EINVAL;\n\n'
      '\tret = gpumem_free_entry(entry);\n'
      '\tkgsl_mem_entry_put(entry);\n\n'
      '\treturn ret;\n'
      '}',
      'static long gpumem_free_entry_defer(struct kgsl_device_private *dev_priv,\n'
      '\t\tstruct kgsl_mem_entry *entry)\n'
      '{\n'
      '\tstruct kgsl_device *device = dev_priv->device;\n'
      '\tstruct kgsl_context *ctx, *defer_ctx = NULL;\n'
      '\tunsigned int defer_ts = 0, queued = 0, retired = 0;\n'
      '\tint id;\n'
      '\tlong ret;\n\n'
      '\tread_lock(&device->context_lock);\n'
      '\tidr_for_each_entry(&device->context_idr, ctx, id) {\n'
      '\t\tif (!ctx || ctx->proc_priv != dev_priv->process_priv)\n'
      '\t\t\tcontinue;\n'
      '\t\tif (!_kgsl_context_get(ctx))\n'
      '\t\t\tcontinue;\n'
      '\t\tkgsl_readtimestamp(device, ctx, KGSL_TIMESTAMP_QUEUED, &queued);\n'
      '\t\tkgsl_readtimestamp(device, ctx, KGSL_TIMESTAMP_RETIRED, &retired);\n'
      '\t\tif (timestamp_cmp(queued, retired) > 0) {\n'
      '\t\t\tif (defer_ctx)\n'
      '\t\t\t\tkgsl_context_put(defer_ctx);\n'
      '\t\t\tdefer_ctx = ctx;\n'
      '\t\t\tdefer_ts = queued;\n'
      '\t\t} else {\n'
      '\t\t\tkgsl_context_put(ctx);\n'
      '\t\t}\n'
      '\t}\n'
      '\tread_unlock(&device->context_lock);\n\n'
      '\tif (!defer_ctx)\n'
      '\t\treturn gpumem_free_entry(entry);\n\n'
      '\tret = gpumem_free_entry_on_timestamp(device, entry, defer_ctx, defer_ts);\n'
      '\tif (ret && ret != -EBUSY) {\n'
      '\t\tdevice->ftbl->waittimestamp(device, defer_ctx, defer_ts, 2000);\n'
      '\t\tret = gpumem_free_entry(entry);\n'
      '\t}\n'
      '\tkgsl_context_put(defer_ctx);\n'
      '\treturn ret;\n'
      '}\n\n'
      'long kgsl_ioctl_sharedmem_free(struct kgsl_device_private *dev_priv,\n'
      '\t\t\t\t\tunsigned int cmd, void *data)\n'
      '{\n'
      '\tstruct kgsl_sharedmem_free *param = data;\n'
      '\tstruct kgsl_process_private *private = dev_priv->process_priv;\n'
      '\tstruct kgsl_mem_entry *entry;\n'
      '\tlong ret;\n\n'
      '\tentry = kgsl_sharedmem_find(private, (uint64_t) param->gpuaddr);\n'
      '\tif (entry == NULL)\n'
      '\t\treturn -EINVAL;\n\n'
      '\tret = gpumem_free_entry_defer(dev_priv, entry);\n'
      '\tkgsl_mem_entry_put(entry);\n\n'
      '\treturn ret;\n'
      '}\n\n'
      'long kgsl_ioctl_gpumem_free_id(struct kgsl_device_private *dev_priv,\n'
      '\t\t\t\t\tunsigned int cmd, void *data)\n'
      '{\n'
      '\tstruct kgsl_gpumem_free_id *param = data;\n'
      '\tstruct kgsl_process_private *private = dev_priv->process_priv;\n'
      '\tstruct kgsl_mem_entry *entry;\n'
      '\tlong ret;\n\n'
      '\tentry = kgsl_sharedmem_find_id(private, param->id);\n'
      '\tif (entry == NULL)\n'
      '\t\treturn -EINVAL;\n\n'
      '\tret = gpumem_free_entry_defer(dev_priv, entry);\n'
      '\tkgsl_mem_entry_put(entry);\n\n'
      '\treturn ret;\n'
      '}')

patch("drivers/gpu/msm/kgsl.c",
      '\tif (!(param->flags & KGSL_GPUOBJ_FREE_ON_EVENT))\n'
      '\t\tret = gpumem_free_entry(entry);',
      '\tif (!(param->flags & KGSL_GPUOBJ_FREE_ON_EVENT))\n'
      '\t\tret = gpumem_free_entry_defer(dev_priv, entry);')

patch("arch/arm64/kernel/traps.c",
      '/* This registration must happen early, before debug_traps_init(). */\n'
      'void __init trap_init(void)\n'
      '{\n'
      '\tregister_kernel_break_hook(&bug_break_hook);\n'
      '#ifdef CONFIG_KASAN_SW_TAGS\n'
      '\tregister_kernel_break_hook(&kasan_break_hook);\n'
      '#endif\n'
      '}',
      '/*\n'
      ' * Emulate non-hint ARMv8.3 PAuth instructions in EL0 on pre-v8.3 CPUs\n'
      ' * (such as SM6375) when OpenHarmony userspace binaries contain\n'
      ' * -march=armv8.3-a PAC prologues/epilogues alongside BTI/PAC hints.\n'
      ' */\n'
      'static int pauth_emulate_dp(struct pt_regs *regs, u32 instr)\n'
      '{\n'
      '\tu32 op = (instr >> 10) & 0x1f;\n\n'
      '\tif (system_supports_address_auth())\n'
      '\t\treturn 1;\n'
      '\tif (op > 0x11)\n'
      '\t\treturn 1;\n'
      '\tif (op >= 0x08 && ((instr >> 5) & 0x1f) != 0x1f)\n'
      '\t\treturn 1;\n\n'
      '\tarm64_skip_faulting_instruction(regs, AARCH64_INSN_SIZE);\n'
      '\treturn 0;\n'
      '}\n\n'
      'static int pauth_emulate_ret(struct pt_regs *regs, u32 instr)\n'
      '{\n'
      '\tif (system_supports_address_auth())\n'
      '\t\treturn 1;\n\n'
      '\tregs->pc = regs->regs[30];\n'
      '\tuser_fastforward_single_step(current);\n'
      '\treturn 0;\n'
      '}\n\n'
      'static int pauth_emulate_br(struct pt_regs *regs, u32 instr)\n'
      '{\n'
      '\tunsigned long target;\n\n'
      '\tif (system_supports_address_auth())\n'
      '\t\treturn 1;\n'
      '\tif (!(instr & BIT(24)) && (instr & 0x1f) != 0x1f)\n'
      '\t\treturn 1;\n\n'
      '\ttarget = pt_regs_read_reg(regs, (instr >> 5) & 0x1f);\n'
      '\tif (instr & BIT(21))\n'
      '\t\tregs->regs[30] = regs->pc + AARCH64_INSN_SIZE;\n'
      '\tregs->pc = target;\n'
      '\tuser_fastforward_single_step(current);\n'
      '\treturn 0;\n'
      '}\n\n'
      'static int pauth_emulate_ga(struct pt_regs *regs, u32 instr)\n'
      '{\n'
      '\tu32 rm = (instr >> 16) & 0x1f;\n'
      '\tu64 val, mod, x;\n\n'
      '\tif (system_supports_generic_auth())\n'
      '\t\treturn 1;\n\n'
      '\tval = pt_regs_read_reg(regs, (instr >> 5) & 0x1f);\n'
      '\tmod = (rm == 31) ? regs->sp : regs->regs[rm];\n'
      '\tx = val ^ mod ^ (val * 0x9e3779b97f4a7c15ULL);\n'
      '\tx ^= x >> 30;\n'
      '\tx *= 0xbf58476d1ce4e5b9ULL;\n'
      '\tx ^= x >> 27;\n'
      '\tx *= 0x94d049bb133111ebULL;\n'
      '\tx ^= x >> 31;\n'
      '\tpt_regs_write_reg(regs, instr & 0x1f, x & 0xffffffff00000000ULL);\n'
      '\tarm64_skip_faulting_instruction(regs, AARCH64_INSN_SIZE);\n'
      '\treturn 0;\n'
      '}\n\n'
      'static struct undef_hook pauth_undef_hooks[] = {\n'
      '\t{\n'
      '\t\t.instr_mask\t= 0xFFFF8000,\n'
      '\t\t.instr_val\t= 0xDAC10000,\n'
      '\t\t.pstate_mask\t= PSR_AA32_MODE_MASK,\n'
      '\t\t.pstate_val\t= PSR_MODE_EL0t,\n'
      '\t\t.fn\t\t= pauth_emulate_dp,\n'
      '\t},\n'
      '\t{\n'
      '\t\t.instr_mask\t= 0xFFFFFBFF,\n'
      '\t\t.instr_val\t= 0xD65F0BFF,\n'
      '\t\t.pstate_mask\t= PSR_AA32_MODE_MASK,\n'
      '\t\t.pstate_val\t= PSR_MODE_EL0t,\n'
      '\t\t.fn\t\t= pauth_emulate_ret,\n'
      '\t},\n'
      '\t{\n'
      '\t\t.instr_mask\t= 0xFEDFF800,\n'
      '\t\t.instr_val\t= 0xD61F0800,\n'
      '\t\t.pstate_mask\t= PSR_AA32_MODE_MASK,\n'
      '\t\t.pstate_val\t= PSR_MODE_EL0t,\n'
      '\t\t.fn\t\t= pauth_emulate_br,\n'
      '\t},\n'
      '\t{\n'
      '\t\t.instr_mask\t= 0xFFE0FC00,\n'
      '\t\t.instr_val\t= 0x9AC03000,\n'
      '\t\t.pstate_mask\t= PSR_AA32_MODE_MASK,\n'
      '\t\t.pstate_val\t= PSR_MODE_EL0t,\n'
      '\t\t.fn\t\t= pauth_emulate_ga,\n'
      '\t},\n'
      '};\n\n'
      '/* This registration must happen early, before debug_traps_init(). */\n'
      'void __init trap_init(void)\n'
      '{\n'
      '\tsize_t i;\n\n'
      '\tregister_kernel_break_hook(&bug_break_hook);\n'
      '#ifdef CONFIG_KASAN_SW_TAGS\n'
      '\tregister_kernel_break_hook(&kasan_break_hook);\n'
      '#endif\n'
      '\tfor (i = 0; i < ARRAY_SIZE(pauth_undef_hooks); i++)\n'
      '\t\tregister_undef_hook(&pauth_undef_hooks[i]);\n'
      '}')

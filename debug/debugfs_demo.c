/* SPDX-License-Identifier: GPL-2.0-only OR 0BSD */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/compiler.h>
#include <linux/debugfs.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/printk.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h>

#define DEBUGFS_DEMO_MESSAGE_CAPACITY_WITH_NUL_AND_LF 64
#define DEBUGFS_DEMO_MESSAGE_NAME "message"
#define DEBUGFS_DEMO_ENABLED_NAME "enabled"

static struct dentry *gs_debugfs_dir;
static DEFINE_MUTEX(gs_values_mutex);
static char gs_stored_message[DEBUGFS_DEMO_MESSAGE_CAPACITY_WITH_NUL_AND_LF];
static bool gs_is_message_access_enabled;

static int demo_show_value(struct seq_file *mut_seq, void *mut_data)
{
	int ret = 0;

	mutex_lock(&gs_values_mutex);
	if (mut_seq->private == &gs_is_message_access_enabled) {
		seq_printf(mut_seq, "%d\n", gs_is_message_access_enabled);
	} else if (gs_is_message_access_enabled) {
		seq_printf(mut_seq, "%s\n", gs_stored_message);
	} else {
		ret = -EACCES;
	}
	mutex_unlock(&gs_values_mutex);
	return ret;
}

static int demo_open_value(struct inode *mut_inode, struct file *mut_file)
{
	return single_open(mut_file, demo_show_value, mut_inode->i_private);
}

static ssize_t demo_read_value(struct file *mut_file, char __user *mut_buf, size_t count,
			       loff_t *mut_pos)
{
	bool is_file_named_enabled = file_inode(mut_file)->i_private ==
				     &gs_is_message_access_enabled;
	const char *name = (is_file_named_enabled) ?
			   DEBUGFS_DEMO_ENABLED_NAME :
			   DEBUGFS_DEMO_MESSAGE_NAME;
	ssize_t ret;

	if (!is_file_named_enabled && !READ_ONCE(gs_is_message_access_enabled)) {
		ret = -EACCES;
	} else {
		ret = seq_read(mut_file, mut_buf, count, mut_pos);
	}

	if (ret != 0 || count == 0) {
		const char *action = (ret == -EACCES) ? " action=disabled" : "";

		pr_info("read  %-7s ret=%3zd%s count=%zu\n", name, ret, action, count);
	}
	return ret;
}

static ssize_t demo_write_value(struct file *mut_file, const char __user *buf, size_t count,
				loff_t *mut_pos)
{
	bool is_file_named_enabled = file_inode(mut_file)->i_private ==
				     &gs_is_message_access_enabled;
	const char *name = (is_file_named_enabled) ?
			   DEBUGFS_DEMO_ENABLED_NAME :
			   DEBUGFS_DEMO_MESSAGE_NAME;
	char input[DEBUGFS_DEMO_MESSAGE_CAPACITY_WITH_NUL_AND_LF];
	const char *action = "";
	ssize_t ret = 0;

	if (!is_file_named_enabled && !READ_ONCE(gs_is_message_access_enabled)) {
		ret = -EACCES;
		action = " action=disabled";
		goto out;
	}
	if (count == 0) {
		goto out;
	}
	if (count >= sizeof(input)) {
		ret = -E2BIG;
		goto out;
	}
	if (copy_from_user(input, buf, count) != 0) {
		ret = -EFAULT;
		goto out;
	}
	input[count] = '\0';

	size_t len = count;

	if (input[len - 1] == '\n') {
		--len;
	}
	if (memchr(input, '\0', len) != NULL || memchr(input, '\n', len) != NULL) {
		ret = -EINVAL;
		goto out;
	}
	if (is_file_named_enabled && (len != 1 || (input[0] != '0' && input[0] != '1'))) {
		ret = -EINVAL;
		goto out;
	}
	if (len > sizeof(input) - 2) {
		ret = -E2BIG;
		goto out;
	}

	mutex_lock(&gs_values_mutex);
	if (is_file_named_enabled) {
		WRITE_ONCE(gs_is_message_access_enabled, input[0] == '1');
	} else if (gs_is_message_access_enabled) {
		memcpy(gs_stored_message, input, len);
		gs_stored_message[len] = '\0';
	} else {
		ret = -EACCES;
		action = " action=disabled";
	}
	mutex_unlock(&gs_values_mutex);
	if (ret != 0) {
		goto out;
	}

	ret = (ssize_t)count;

out:
	if (ret <= 0) {
		pr_info("write %-7s ret=%3zd%s count=%zu\n", name, ret, action, count);
	} else {
		pr_info("write %-7s ret=%3zd data=%*pE count=%zu\n", name, ret, (int)ret, input,
			count);
	}
	return ret;
}

static const struct file_operations gs_debugfs_ops = {
	.owner = THIS_MODULE,
	.open = demo_open_value,
	.read = demo_read_value,
	.write = demo_write_value,
	.llseek = seq_lseek,
	.release = single_release,
};

static int __init init_debugfs_demo_module(void)
{
	int ret;

	struct dentry *dir = debugfs_create_dir(KBUILD_MODNAME, NULL);
	if (IS_ERR(dir)) {
		ret = (int)PTR_ERR(dir);
		pr_err("debugfs_create_dir failed: %d\n", ret);
		return ret;
	}

	const struct dentry *enabled_file = debugfs_create_file(DEBUGFS_DEMO_ENABLED_NAME, 0600,
								dir, &gs_is_message_access_enabled,
								&gs_debugfs_ops);
	if (IS_ERR(enabled_file)) {
		ret = (int)PTR_ERR(enabled_file);
		pr_err("debugfs_create_file failed for %s: %d\n", DEBUGFS_DEMO_ENABLED_NAME, ret);
		goto err_remove_dir;
	}

	const struct dentry *message_file = debugfs_create_file(DEBUGFS_DEMO_MESSAGE_NAME, 0600,
								dir, gs_stored_message,
								&gs_debugfs_ops);
	if (IS_ERR(message_file)) {
		ret = (int)PTR_ERR(message_file);
		pr_err("debugfs_create_file failed for %s: %d\n", DEBUGFS_DEMO_MESSAGE_NAME, ret);
		goto err_remove_dir;
	}

	gs_debugfs_dir = dir;
	pr_info("loaded; use enabled to control message access under %s in debugfs\n",
		KBUILD_MODNAME);
	return 0;

err_remove_dir:
	debugfs_remove(dir);
	dir = NULL;
	return ret;
}

static void __exit exit_debugfs_demo_module(void)
{
	debugfs_remove(gs_debugfs_dir);
	gs_debugfs_dir = NULL;
	pr_info("unloaded\n");
}

module_init(init_debugfs_demo_module);
module_exit(exit_debugfs_demo_module);

MODULE_LICENSE("Dual BSD/GPL");
MODULE_DESCRIPTION("Gate access to a stored message through debugfs");
MODULE_VERSION("1.0");

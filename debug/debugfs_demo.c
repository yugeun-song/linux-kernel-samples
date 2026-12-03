/* SPDX-License-Identifier: 0BSD */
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

static struct dentry *gs_debug_dir;
static DEFINE_MUTEX(gs_values_lock);
static char gs_message[DEBUGFS_DEMO_MESSAGE_CAPACITY_WITH_NUL_AND_LF];
static bool gs_enabled;

static int demo_value_show(struct seq_file *seq, void *data)
{
	int ret = 0;

	mutex_lock(&gs_values_lock);
	if (seq->private == &gs_enabled) {
		seq_printf(seq, "%d\n", gs_enabled);
	} else if (gs_enabled) {
		seq_printf(seq, "%s\n", gs_message);
	} else {
		ret = -EACCES;
	}
	mutex_unlock(&gs_values_lock);
	return ret;
}

static int demo_value_open(struct inode *inode, struct file *file)
{
	return single_open(file, demo_value_show, inode->i_private);
}

static ssize_t demo_value_read(struct file *file, char __user *buf, size_t count, loff_t *pos)
{
	bool is_enabled_file = file_inode(file)->i_private == &gs_enabled;
	const char *name = is_enabled_file ? DEBUGFS_DEMO_ENABLED_NAME : DEBUGFS_DEMO_MESSAGE_NAME;
	ssize_t ret;

	if (!is_enabled_file && !READ_ONCE(gs_enabled)) {
		ret = -EACCES;
	} else {
		ret = seq_read(file, buf, count, pos);
	}

	if (ret != 0 || count == 0) {
		const char *action = ret == -EACCES ? " action=disabled" : "";

		pr_info("read  %-7s ret=%3zd%s count=%zu\n", name, ret, action, count);
	}
	return ret;
}

static ssize_t demo_value_write(struct file *file, const char __user *buf, size_t count,
				loff_t *pos)
{
	bool is_enabled_file = file_inode(file)->i_private == &gs_enabled;
	const char *name = is_enabled_file ? DEBUGFS_DEMO_ENABLED_NAME : DEBUGFS_DEMO_MESSAGE_NAME;
	char input[DEBUGFS_DEMO_MESSAGE_CAPACITY_WITH_NUL_AND_LF];
	const char *action = "";
	size_t len = count;
	ssize_t ret = 0;

	if (!is_enabled_file && !READ_ONCE(gs_enabled)) {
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
	if (input[len - 1] == '\n') {
		--len;
	}
	if (memchr(input, '\0', len) != NULL || memchr(input, '\n', len) != NULL) {
		ret = -EINVAL;
		goto out;
	}
	if (is_enabled_file && (len != 1 || (input[0] != '0' && input[0] != '1'))) {
		ret = -EINVAL;
		goto out;
	}
	if (len > sizeof(input) - 2) {
		ret = -E2BIG;
		goto out;
	}

	mutex_lock(&gs_values_lock);
	if (is_enabled_file) {
		WRITE_ONCE(gs_enabled, input[0] == '1');
	} else if (gs_enabled) {
		memcpy(gs_message, input, len);
		gs_message[len] = '\0';
	} else {
		ret = -EACCES;
		action = " action=disabled";
	}
	mutex_unlock(&gs_values_lock);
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

static const struct file_operations value_fops = {
	.owner = THIS_MODULE,
	.open = demo_value_open,
	.read = demo_value_read,
	.write = demo_value_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static int __init init_debugfs_demo_module(void)
{
	const char *name = DEBUGFS_DEMO_ENABLED_NAME;
	struct dentry *file;
	int ret;

	gs_debug_dir = debugfs_create_dir(KBUILD_MODNAME, NULL);
	if (IS_ERR(gs_debug_dir)) {
		ret = (int)PTR_ERR(gs_debug_dir);
		pr_err("debugfs_create_dir failed: %d\n", ret);
		return ret;
	}

	file = debugfs_create_file(name, 0600, gs_debug_dir, &gs_enabled, &value_fops);
	if (IS_ERR(file)) {
		goto err_remove_debugfs;
	}

	name = DEBUGFS_DEMO_MESSAGE_NAME;
	file = debugfs_create_file(name, 0600, gs_debug_dir, gs_message, &value_fops);
	if (IS_ERR(file)) {
		goto err_remove_debugfs;
	}

	pr_info("loaded; use enabled to control message access under %s in debugfs\n",
		KBUILD_MODNAME);
	return 0;

err_remove_debugfs:
	ret = (int)PTR_ERR(file);
	pr_err("debugfs_create_file failed for %s: %d\n", name, ret);
	debugfs_remove(gs_debug_dir);
	return ret;
}

static void __exit exit_debugfs_demo_module(void)
{
	debugfs_remove(gs_debug_dir);
	pr_info("unloaded\n");
}

module_init(init_debugfs_demo_module);
module_exit(exit_debugfs_demo_module);

MODULE_LICENSE("Dual BSD/GPL");
MODULE_DESCRIPTION("Gate access to a stored message through debugfs");
MODULE_VERSION("1.0");

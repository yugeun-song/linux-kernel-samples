/* SPDX-License-Identifier: GPL-2.0-only OR 0BSD */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

/*
 * Demonstrates two RCU pointer guarantees on a plain integer:
 * 1. A reader already inside rcu_read_lock() keeps seeing the original value
 *    even if a writer replaces gs_value before the reader finishes.
 * 2. Once a writer finishes rcu_assign_pointer() and synchronize_rcu(), every
 *    reader sees the updated pointer and value.
 */

#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/cpumask.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/lockdep.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/sched/task.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/types.h>

#define MIN_ONLINE_CPUS 2U
#define MAX_WRITERS 2U
#define RUN_DURATION_MS 10000U
#define READER_HOLD_MS 50U
#define READER_INTERVAL_MS 500U
#define WRITER_INTERVAL_MS 1200U

static int __rcu *gs_value;
static DEFINE_SPINLOCK(gs_writer_lock);
static struct task_struct **gs_reader_tasks;
static struct task_struct **gs_writer_tasks;
static int *gs_writer_values;
static unsigned int gs_n_readers;
static unsigned int gs_n_writers;
static unsigned long gs_stop_jiffies;
static atomic_t gs_remaining_ready_count;
static DECLARE_COMPLETION(gs_start_barrier);

static void wait_for_start_barrier(void)
{
	if (atomic_dec_and_test(&gs_remaining_ready_count)) {
		complete_all(&gs_start_barrier);
	} else {
		wait_for_completion(&gs_start_barrier);
	}
}

static void sleep_until_deadline(unsigned int interval_ms)
{
	unsigned long now = jiffies;
	if (time_after_eq(now, gs_stop_jiffies)) {
		return;
	}

	unsigned long remaining = gs_stop_jiffies - now;
	unsigned long timeout = min(msecs_to_jiffies(interval_ms), remaining);

	schedule_timeout_interruptible(timeout);
}

static int run_rcu_reader(void *mut_data_nullable)
{
	wait_for_start_barrier();

	while (!kthread_should_stop() && time_before(jiffies, gs_stop_jiffies)) {
		rcu_read_lock();
		const int *p = rcu_dereference(gs_value);
		if (p != NULL) {
			int before = READ_ONCE(*p);

			pr_info("%s: read start ptr=%p val=%d\n", current->comm, p, before);
			mdelay(READER_HOLD_MS);
			int after = READ_ONCE(*p);

			pr_info("%s: read end   ptr=%p val=%d\n", current->comm, p, after);
			if (after != before) {
				pr_err("%s: value changed mid-read (%d -> %d)\n", current->comm,
				       before, after);
			}
		}
		rcu_read_unlock();

		sleep_until_deadline(READER_INTERVAL_MS);
	}

	pr_info("%s: done\n", current->comm);
	return 0;
}

static int run_rcu_writer(void *mut_data)
{
	const int my_val = *(const int *)mut_data;

	wait_for_start_barrier();

	while (!kthread_should_stop() && time_before(jiffies, gs_stop_jiffies)) {
		sleep_until_deadline(WRITER_INTERVAL_MS);
		if (kthread_should_stop() || time_after_eq(jiffies, gs_stop_jiffies)) {
			break;
		}

		int *next = kmalloc(sizeof(*next), GFP_KERNEL);
		if (next == NULL) {
			pr_err("%s: kmalloc failed\n", current->comm);
			continue;
		}

		*next = my_val;

		spin_lock(&gs_writer_lock);
		int *old = rcu_dereference_protected(gs_value, lockdep_is_held(&gs_writer_lock));
		int old_val = (old != NULL) ? *old : 0;

		rcu_assign_pointer(gs_value, next);
		spin_unlock(&gs_writer_lock);

		pr_info("%s: published  ptr=%p val=%d (old=%p val=%d)\n", current->comm, next,
			my_val, old, old_val);

		synchronize_rcu();

		if (old != NULL) {
			pr_info("%s: freed old  ptr=%p val=%d\n", current->comm, old, old_val);
			kfree(old);
			old = NULL;
		}
	}

	pr_info("%s: done\n", current->comm);
	return 0;
}

static void stop_threads(struct task_struct **mut_threads_nullable, unsigned int count)
{
	if (mut_threads_nullable == NULL) {
		return;
	}

	for (unsigned int i = 0; i < count; ++i) {
		if (mut_threads_nullable[i] != NULL) {
			kthread_stop_put(mut_threads_nullable[i]);
			mut_threads_nullable[i] = NULL;
		}
	}
}

static void cleanup_rcu_pointer_module(void)
{
	complete_all(&gs_start_barrier);
	stop_threads(gs_writer_tasks, gs_n_writers);
	stop_threads(gs_reader_tasks, gs_n_readers);
	kfree(gs_writer_tasks);
	gs_writer_tasks = NULL;
	kfree(gs_reader_tasks);
	gs_reader_tasks = NULL;
	kfree(gs_writer_values);
	gs_writer_values = NULL;
	gs_n_writers = 0;
	gs_n_readers = 0;

	spin_lock(&gs_writer_lock);
	int *old = rcu_dereference_protected(gs_value, lockdep_is_held(&gs_writer_lock));
	RCU_INIT_POINTER(gs_value, NULL);
	spin_unlock(&gs_writer_lock);

	if (old != NULL) {
		synchronize_rcu();
		kfree(old);
		old = NULL;
	}
}

static int __init init_rcu_pointer_module(void)
{
	unsigned int n_cpus = num_online_cpus();
	if (n_cpus < MIN_ONLINE_CPUS) {
		pr_err("need at least %u online CPUs (online=%u)\n", MIN_ONLINE_CPUS, n_cpus);
		return -EINVAL;
	}

	gs_n_writers = (n_cpus == MIN_ONLINE_CPUS) ? 1U : MAX_WRITERS;
	gs_n_readers = n_cpus - gs_n_writers;

	int ret = -ENOMEM;

	gs_reader_tasks = kcalloc(gs_n_readers, sizeof(*gs_reader_tasks), GFP_KERNEL);
	if (gs_reader_tasks == NULL) {
		goto err_cleanup;
	}

	gs_writer_tasks = kcalloc(gs_n_writers, sizeof(*gs_writer_tasks), GFP_KERNEL);
	if (gs_writer_tasks == NULL) {
		goto err_cleanup;
	}

	gs_writer_values = kcalloc(gs_n_writers, sizeof(*gs_writer_values), GFP_KERNEL);
	if (gs_writer_values == NULL) {
		goto err_cleanup;
	}

	int *init_val = kmalloc(sizeof(*init_val), GFP_KERNEL);
	if (init_val == NULL) {
		goto err_cleanup;
	}
	*init_val = 0;
	RCU_INIT_POINTER(gs_value, init_val);

	for (unsigned int i = 0; i < gs_n_readers; ++i) {
		struct task_struct *t = kthread_create(run_rcu_reader, NULL, "rcu_rd/%u", i + 1);
		if (IS_ERR(t)) {
			ret = (int)PTR_ERR(t);
			goto err_cleanup;
		}
		get_task_struct(t);
		gs_reader_tasks[i] = t;
	}

	for (unsigned int i = 0; i < gs_n_writers; ++i) {
		gs_writer_values[i] = (int)(i + 1);
		struct task_struct *t = kthread_create(run_rcu_writer, &gs_writer_values[i],
						       "rcu_wr/%u", i + 1);
		if (IS_ERR(t)) {
			ret = (int)PTR_ERR(t);
			goto err_cleanup;
		}
		get_task_struct(t);
		gs_writer_tasks[i] = t;
	}

	atomic_set(&gs_remaining_ready_count, (int)(gs_n_readers + gs_n_writers));
	reinit_completion(&gs_start_barrier);
	gs_stop_jiffies = jiffies + msecs_to_jiffies(RUN_DURATION_MS);

	for (unsigned int i = 0; i < gs_n_readers; ++i) {
		wake_up_process(gs_reader_tasks[i]);
	}
	for (unsigned int i = 0; i < gs_n_writers; ++i) {
		wake_up_process(gs_writer_tasks[i]);
	}

	wait_for_completion(&gs_start_barrier);

	pr_info("loaded; cpus=%u readers=%u writers=%u duration=%ums\n", n_cpus, gs_n_readers,
		gs_n_writers, RUN_DURATION_MS);
	return 0;

err_cleanup:
	cleanup_rcu_pointer_module();
	return ret;
}

static void __exit exit_rcu_pointer_module(void)
{
	cleanup_rcu_pointer_module();
	pr_info("unloaded\n");
}

module_init(init_rcu_pointer_module);
module_exit(exit_rcu_pointer_module);

MODULE_LICENSE("Dual BSD/GPL");
MODULE_DESCRIPTION("RCU pointer swap on a plain int with concurrent readers and writers");
MODULE_VERSION("1.0");

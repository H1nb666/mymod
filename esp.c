#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/mm.h>
#include <linux/slab.h>

MODULE_LICENSE("GPL");
static struct proc_dir_entry *esp_entry;
static pid_t target_pid = 0;
module_param(target_pid, int, 0644);
static char esp_buf[4096];
static size_t esp_len = 0;

static ssize_t esp_write(struct file *f, const char __user *ubuf, size_t count, loff_t *ppos) {
    char kb[128];
    unsigned long addr; size_t len; char op;
    struct task_struct *t;
    struct mm_struct *mm;

    if (count >= sizeof(kb)) return -EINVAL;
    if (copy_from_user(kb, ubuf, count)) return -EFAULT;
    kb[count] = 0;
    
    if (sscanf(kb, "%c %lx %zu", &op, &addr, &len) != 3) return -EINVAL;
    if (op != 'r') return -EINVAL;

    rcu_read_lock();
    t = pid_task(find_vpid(target_pid), PIDTYPE_PID);
    if (!t) {
        rcu_read_unlock();
        return -ESRCH;
    }
    mm = get_task_mm(t);
    rcu_read_unlock();

    if (!mm) return -ESRCH;

    if (len > sizeof(esp_buf)) len = sizeof(esp_buf);
    
    int ret = access_process_vm(t, addr, esp_buf, len, 0);
    if (ret > 0) {
        esp_len = ret;
    } else {
        esp_len = 0;
    }
    mmput(mm);
    return count;
}

static ssize_t esp_read(struct file *f, char __user *ubuf, size_t count, loff_t *ppos) {
    if (*ppos >= esp_len) return 0;
    size_t n = min(count, esp_len - (size_t)*ppos);
    if (copy_to_user(ubuf, esp_buf + *ppos, n)) return -EFAULT;
    *ppos += n;
    return n;
}

static const struct proc_ops esp_pops = {
    .proc_read  = esp_read,
    .proc_write = esp_write,
};

static int __init esp_init(void) {
    esp_entry = proc_create("esp", 0666, NULL, &esp_pops);
    if (!esp_entry) return -ENOMEM;
    pr_info("esp: loaded, target_pid=%d\n", target_pid);
    return 0;
}

static void __exit esp_exit(void) {
    proc_remove(esp_entry);
}

module_init(esp_init);
module_exit(esp_exit);

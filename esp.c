#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/mm.h>
#include <linux/kprobes.h>
#include <linux/slab.h>

MODULE_LICENSE("GPL");
static struct proc_dir_entry *esp_entry;
static pid_t target_pid = 0;
module_param(target_pid, int, 0644);
static char esp_buf[4096];
static size_t esp_len = 0;

static unsigned long ksym(const char *name) {
    struct kprobe kp = { .symbol_name = name };
    unsigned long addr = 0;
    if (register_kprobe(&kp) == 0) {
        addr = (unsigned long)kp.addr;
        unregister_kprobe(&kp);
    }
    return addr;
}

static struct mm_struct *get_target_mm(void) {
    struct task_struct *t;
    struct mm_struct *mm = NULL;
    rcu_read_lock();
    t = pid_task(find_vpid(target_pid), PIDTYPE_PID);
    if (t) mm = get_task_mm(t);
    rcu_read_unlock();
    return mm;
}

static int kmem_read(struct mm_struct *mm, unsigned long va, void *buf, size_t len) {
    size_t done = 0;
    while (done < len) {
        unsigned long cur = va + done;
        pgd_t *pgd = pgd_offset(mm, cur);
        p4d_t *p4d; pud_t *pud; pmd_t *pmd; pte_t *pte;
        unsigned long pfn, off; size_t chunk; void *kaddr;

        if (pgd_none(*pgd) || pgd_bad(*pgd)) return -EFAULT;
        p4d = p4d_offset(pgd, cur);
        if (p4d_none(*p4d)) return -EFAULT;
        pud = pud_offset(p4d, cur);
        if (pud_none(*pud) || pud_bad(*pud)) return -EFAULT;
        pmd = pmd_offset(pud, cur);
        if (pmd_none(*pmd)) return -EFAULT;

        if (pmd_leaf(*pmd)) {
            unsigned long pa = (pmd_val(*pmd) & PAGE_MASK) | (cur & ~PMD_MASK);
            chunk = min(len - done, (size_t)(PMD_SIZE - (cur & ~PMD_MASK)));
            memcpy((char *)buf + done, __va(pa), chunk);
            done += chunk;
            continue;
        }

        pte = pte_offset_kernel(pmd, cur);
        if (!pte || pte_none(*pte)) return -EFAULT;
        pfn = pte_pfn(*pte);
        if (!pfn_valid(pfn)) return -EFAULT;
        
        off = cur & ~PAGE_MASK;
        chunk = min(len - done, (size_t)(PAGE_SIZE - off));
        kaddr = page_address(pfn_to_page(pfn));
        if (!kaddr) kaddr = __va(pfn << PAGE_SHIFT);
        memcpy((char *)buf + done, (char *)kaddr + off, chunk);
        done += chunk;
    }
    return 0;
}

static ssize_t esp_write(struct file *f, const char __user *ubuf, size_t count, loff_t *ppos) {
    char kb[128];
    unsigned long addr; size_t len; char op;

    if (count >= sizeof(kb)) return -EINVAL;
    if (copy_from_user(kb, ubuf, count)) return -EFAULT;
    kb[count] = 0;
    
    if (sscanf(kb, "%c %lx %zu", &op, &addr, &len) != 3) return -EINVAL;
    if (op != 'r') return -EINVAL;

    struct mm_struct *mm = get_target_mm();
    if (!mm) return -ESRCH;

    void *tmp = kvmalloc(len, GFP_KERNEL);
    if (!tmp) { mmput(mm); return -ENOMEM; }
    
    if (kmem_read(mm, addr, tmp, len) == 0) {
        memcpy(esp_buf, tmp, min(len, sizeof(esp_buf)));
        esp_len = len;
    } else {
        esp_len = 0;
    }
    kvfree(tmp);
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

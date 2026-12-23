// SPDX-License-Identifier: GPL-2.0-only

#include <linux/module.h>
#include <linux/hex.h>
#include "r6_curve.h"
#include "r6_policy.h"
#include <linux/workqueue.h>
#include <linux/pm.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/delay.h>
#include <linux/dmi.h>
#include <linux/wmi.h>
#include <linux/acpi.h>
#include <linux/slab.h>
#include <linux/hwmon.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>

#define R6_GUID "A70591CE-A997-11DA-B012-B622A1EF5492"
#define R6_THERMAL_READ 0x09

#define R6_CACHE_MS 2000

struct r6_cache {
    u64 value;
    unsigned long updated;
    bool valid;
};

struct r6_data {
    struct wmi_device *wdev;
    struct mutex lock;
    bool testing, suspended, fault, owned[2];
    int applied[2];
    struct r6_policy policy;
    unsigned long expires, spinup;
    struct delayed_work watchdog;
    struct r6_cache cache[3][8];
};

static int r6_read_locked(struct r6_data *data,
                   u8 operation, u8 channel, u64 *value)
{
    u8 args[4] = { operation, channel, 0, 0 };

    struct acpi_buffer input = {
        .length = sizeof(args),
        .pointer = args,
    };

    struct acpi_buffer output = {
        .length = ACPI_ALLOCATE_BUFFER,
        .pointer = NULL,
    };

    union acpi_object *obj;
    acpi_status status;
    int ret = 0;
    struct r6_cache *cache;

    if (operation < 0x02 || operation > 0x04 ||
        channel >= 8)
        return -EINVAL;

    cache = &data->cache[operation - 0x02][channel];


    if (cache->valid &&
        time_before(jiffies, cache->updated +
                    msecs_to_jiffies(R6_CACHE_MS))) {
        *value = cache->value;
        return 0;
    }

    status = wmidev_evaluate_method(
        data->wdev, 0, R6_THERMAL_READ,
        &input, &output);

    if (ACPI_FAILURE(status)) {
        ret = -EIO;
        goto out;
    }

    obj = output.pointer;

    if (!obj || obj->type != ACPI_TYPE_INTEGER) {
        ret = -EPROTO;
        goto out;
    }

    *value = obj->integer.value;

    if (*value == 0xffffffffULL ||
        *value == U64_MAX) {
        ret = -EIO;
        goto out;
    }

    if ((operation == 0x02 && *value > 150) ||
        (operation == 0x03 && *value > 30000) ||
        (operation == 0x04 && *value > 100)) {
        ret = -ERANGE;
        goto out;
    }

    cache->value = *value;
    cache->updated = jiffies;
    cache->valid = true;

out:
    if (ret) {
        cache->valid = false;
        dev_warn_ratelimited(&data->wdev->dev,
            "Telemetry error: operation 0x%02x channel 0x%02x error %d\n",
            operation, channel, ret);
    }

    kfree(output.pointer);
    return ret;
}

/* WMAX 0x0a operation 2 only. Never issue the shared mode command.
 * Limit writes to front (6) and top (7). Do not lower an existing duty.
 */
static ssize_t chassis_boost_store(struct device *dev,
                                   struct device_attribute *attr,
                                   const char *buf, size_t count)
{
    struct r6_data *data = dev_get_drvdata(dev);
    struct acpi_buffer output = { ACPI_ALLOCATE_BUFFER, NULL };
    union acpi_object *obj;
    u8 args[4] = { 2, 0, 0, 0 };
    struct acpi_buffer input = { sizeof(args), args };
    acpi_status status;
    u64 duty;
    int ret;

    if (sysfs_streq(buf, "front"))
        args[1] = 6;
    else if (sysfs_streq(buf, "top"))
        args[1] = 7;
    else
        return -EINVAL;

    args[2] = 60;
    mutex_lock(&data->lock);
    if (data->testing || data->suspended || data->fault || data->policy.mode != R6_AUTO) {
        ret = -EBUSY;
        goto unlock;
    }
    data->cache[2][args[1]].valid = false;
    ret = r6_read_locked(data, 4, args[1], &duty);
    if (ret || duty >= args[2])
        goto unlock;

    status = wmidev_evaluate_method(data->wdev, 0, 0x0a, &input, &output);
    obj = output.pointer;
    if (ACPI_FAILURE(status) || !obj || obj->type != ACPI_TYPE_INTEGER ||
        obj->integer.value != 0)
        ret = -EIO;
    kfree(output.pointer);
    data->cache[1][args[1]].valid = false;
    data->cache[2][args[1]].valid = false;
unlock:
    mutex_unlock(&data->lock);
    return ret ? ret : count;
}
static DEVICE_ATTR_WO(chassis_boost);
/* Read only the mode and duty bytes referenced by this BIOS's WMAX.
 * RWIO is not serialized. Hold the same lock used by all WMI calls.
 * The AML does not signal mailbox timeouts, so compare repeated samples.
 */
static ssize_t cooling_snapshot_show(struct device *dev,
                                     struct device_attribute *attr, char *buf)
{
    static const u8 regs[] = { 0x80, 0x81, 0x82, 0x36, 0x37, 0x38 };
    struct r6_data *data = dev_get_drvdata(dev);
    union acpi_object argv[3] = {
        { .integer = { ACPI_TYPE_INTEGER, 0 } },
        { .integer = { ACPI_TYPE_INTEGER, 0 } },
        { .integer = { ACPI_TYPE_INTEGER, 2 } },
    };
    struct acpi_object_list args = { ARRAY_SIZE(argv), argv };
    u8 values[ARRAY_SIZE(regs)];
    unsigned long long result;
    acpi_status status;
    size_t i;

    mutex_lock(&data->lock);
    for (i = 0; i < ARRAY_SIZE(regs); i++) {
        argv[0].integer.value = regs[i];
        status = acpi_evaluate_integer(NULL, "\\_SB.AMW1.RWIO",
                                       &args, &result);
        if (ACPI_FAILURE(status) || result > U8_MAX) {
            mutex_unlock(&data->lock);
            return -EIO;
        }
        values[i] = result;
    }
    mutex_unlock(&data->lock);
    return sysfs_emit(buf, "80=%02x 81=%02x 82=%02x 36=%02x 37=%02x 38=%02x\n",
                      values[0], values[1], values[2],
                      values[3], values[4], values[5]);
}
static DEVICE_ATTR_RO(cooling_snapshot);

/* BIOS 1.0.23 AMW1.RWIO, restricted to the six verified offsets.
 * No user-supplied offsets or values. Never write CPU mode or duty.
 */
static int r6_byte(u8 reg, int value)
{
    union acpi_object argv[3] = {
        { .integer = { ACPI_TYPE_INTEGER, reg } },
        { .integer = { ACPI_TYPE_INTEGER, value < 0 ? 0 : value } },
        { .integer = { ACPI_TYPE_INTEGER, value < 0 ? 2 : 3 } },
    };
    struct acpi_object_list args = { ARRAY_SIZE(argv), argv };
    unsigned long long result;

    if (value >= 0 &&
        !(((reg == 0x81 || reg == 0x82) && (value == 0 || value == 0xe0)) ||
          ((reg == 0x37 || reg == 0x38) &&
           (value == 115 || value == 128 || value == 153 || value == 191 || value == 255))))
        return -EINVAL;
    if (ACPI_FAILURE(acpi_evaluate_integer(NULL, "\\_SB.AMW1.RWIO",
                                           &args, &result)) || result > U8_MAX)
        return -EIO;
    return value < 0 ? (int)result : (result == 0xee ? 0 : -EIO);
}

static bool r6_cpu_unchanged(void)
{
    return r6_byte(0x80, -1) == 0 && r6_byte(0x36, -1) == 255;
}

/* Run one bounded trial. Release the lock between polls for hwmon.
 * The sysfs callback keeps the device alive through recovery.
 */
static int r6_auto(u8 mode)
{
    int i;

    for (i = 0; i < 3; i++) {
        r6_byte(mode, 0);
        msleep(100);
        if (r6_byte(mode, -1) == 0 && r6_byte(mode, -1) == 0)
            return 0;
    }
    return -EIO;
}

static ssize_t chassis_test_store(struct device *dev, struct device_attribute *attr,
                                  const char *buf, size_t count)
{
    struct r6_data *data = dev_get_drvdata(dev);
    bool active[2] = { false, false };
    u64 before[2], rpm, cpu, temp, ambient = 0;
    int target = 153, next = 153;
    bool curve = sysfs_streq(buf, "curve");
    bool full_speed = sysfs_streq(buf, "max");
    int i, j, mode, duty, initial, ret = -EIO;
    unsigned long start;
    bool partial = false;

    if (!curve && !full_speed && !sysfs_streq(buf, "timed"))
        return -EINVAL;
    mutex_lock(&data->lock);
    if (data->testing || data->suspended || data->fault || data->policy.mode != R6_AUTO) {
        mutex_unlock(&data->lock);
        return -EBUSY;
    }
    data->testing = true;
    memset(data->cache, 0, sizeof(data->cache));
    if (!r6_cpu_unchanged() || r6_byte(0x81, -1) != 0 ||
        r6_byte(0x82, -1) != 0 ||
        r6_read_locked(data, 3, 5, &cpu) || cpu < 4500 ||
        r6_read_locked(data, 2, 4, &temp) || !temp || temp >= 75)
        goto restore;

    if (curve) {
        if (r6_read_locked(data, 2, 5, &ambient))
            goto restore;
        next = r6_curve(temp, ambient, target);
        if (next < 0)
            goto restore;
        target = max(153, next);
    }
    if (full_speed)
        target = 255;
    start = jiffies;
    for (j = 0; j < 2; j++) {
        initial = r6_byte(0x37 + j, -1);
        if (initial < 0 || initial >= 115 || !r6_cpu_unchanged() ||
            r6_read_locked(data, 3, 6 + j, &before[j]) ||
            r6_byte(0x81 + j, -1) != 0)
            goto restore;
        active[j] = true;
        if (r6_byte(0x81 + j, 0xe0))
            goto restore;
        msleep(50);
        if (r6_byte(0x37 + j, target))
            goto restore;
        msleep(100);
        mode = r6_byte(0x81 + j, -1);
        duty = r6_byte(0x37 + j, -1);
        dev_info(dev, "r6-trial ch=%d before=%llu mode=%d duty=%d\n",
                 j + 6, before[j], mode, duty);
        if (!r6_cpu_unchanged() || mode < 0 || duty < 0)
            goto restore;
        if (mode != 224 || duty != target) {
            if (curve || full_speed)
                goto restore;
            if (r6_auto(0x81 + j))
                goto restore;
            active[j] = false;
            partial = true;
        }
    }

    for (i = 0; time_before(jiffies, start + 60 * HZ); i++) {
        if (!active[0] && !active[1])
            goto restore;
        memset(data->cache, 0, sizeof(data->cache));
        if (!r6_cpu_unchanged() || r6_read_locked(data, 3, 5, &cpu) ||
            cpu < 4500 || r6_read_locked(data, 2, 4, &temp) ||
            !temp || temp >= 75)
            goto restore;
        next = target;
        if (full_speed && (r6_read_locked(data, 2, 5, &ambient) ||
                           !ambient || ambient >= 60))
            goto restore;
        if (curve) {
            if (r6_read_locked(data, 2, 5, &ambient))
                goto restore;
            next = r6_curve(temp, ambient, target);
            if (next < 0)
                goto restore;
            if (i < 5)
                next = max(next, 153);
        }
        for (j = 0; j < 2; j++) {
            if (!active[j])
                continue;
            mode = r6_byte(0x81 + j, -1);
            duty = r6_byte(0x37 + j, -1);
            if (mode != 224 || duty != target ||
                r6_read_locked(data, 3, 6 + j, &rpm) ||
                (i >= 6 && rpm <= before[j] + 50))
                goto restore;
            if (full_speed || i < 4 || i % 5 == 0 || next != target)
                dev_info(dev, "r6-trial ch=%d poll=%d duty=%d next=%d rpm=%llu cpu_rpm=%llu temp=%llu ambient=%llu\n",
                         j + 6, i, duty, next, rpm, cpu, temp, ambient);
            if (next != target) {
                if (!r6_cpu_unchanged() || r6_byte(0x37 + j, next))
                    goto restore;
                msleep(100);
                if (r6_byte(0x37 + j, -1) != next)
                    goto restore;
            }
        }
        target = next;
        mutex_unlock(&data->lock);
        msleep(980);
        mutex_lock(&data->lock);
    }
    ret = partial ? -ENODATA : 0;
restore:
    for (j = 0; j < 2; j++)
        if (active[j] && r6_auto(0x81 + j))
            ret = -EIO;
    if (!r6_cpu_unchanged() || r6_byte(0x81, -1) || r6_byte(0x82, -1))
        ret = -EIO;
    dev_info(dev, "r6-trial completed result=%d\n", ret);
    memset(data->cache, 0, sizeof(data->cache));
    data->testing = false;
    mutex_unlock(&data->lock);
    return ret ? ret : count;
}
static DEVICE_ATTR_WO(chassis_test);

/* Session controls. All register access, readback and ownership transitions
 * share the hwmon lock. Only channels that this session claimed are restored. */
static int r6_release_control(struct r6_data *d)
{
    int j, ret = 0;

    for (j = 0; j < 2; j++) {
        if (!d->owned[j])
            continue;
        if (r6_auto(0x81 + j))
            ret = -EIO;
        else
            d->owned[j] = false;
    }
    d->policy.mode = R6_AUTO;
    d->fault = ret != 0;
    memset(d->cache, 0, sizeof(d->cache));
    return ret;
}

static int r6_control_step(struct r6_data *d, bool start)
{
    u64 cpu, ambient, rpm;
    int j, actual, target[2];

    memset(d->cache, 0, sizeof(d->cache));
    if (!r6_cpu_unchanged() || r6_read_locked(d, 3, 5, &rpm) || rpm < 4500 ||
        r6_read_locked(d, 2, 4, &cpu) || cpu >= 75 || !cpu ||
        r6_read_locked(d, 2, 5, &ambient) || ambient >= 60 || !ambient)
        return -EIO;

    for (j = 0; j < 2; j++) {
        target[j] = r6_target(&d->policy, j, cpu, ambient,
                              start ? 0 : d->applied[j]);
        if (target[j] < 0)
            return -EINVAL;
        if (time_before(jiffies, d->spinup))
            target[j] = max(153, target[j]);
        actual = r6_byte(0x37 + j, -1);
        if (actual < 0 || r6_byte(0x81 + j, -1) != (start ? 0 : 0xe0))
            return -EIO;
        if (start && actual > target[j])
            return -EBUSY;
        if (!start && actual != d->applied[j])
            return -EIO;
        if (r6_read_locked(d, 3, 6 + j, &rpm) ||
            (time_after_eq(jiffies, d->spinup) && rpm < 200))
            return -EIO;
    }

    for (j = 0; j < 2; j++) {
        if (start) {
            d->owned[j] = true;
            if (r6_byte(0x81 + j, 0xe0))
                return -EIO;
            msleep(50);
        }
        if (start || target[j] != d->applied[j]) {
            if (!r6_cpu_unchanged() || r6_byte(0x37 + j, target[j]))
                return -EIO;
            msleep(100);
            if (r6_byte(0x81 + j, -1) != 0xe0 ||
                r6_byte(0x37 + j, -1) != target[j])
                return -EIO;
            d->applied[j] = target[j];
            d->cache[2][6 + j].valid = false;
        }
    }
    return r6_cpu_unchanged() ? 0 : -EIO;
}

static void r6_watchdog(struct work_struct *work)
{
    struct r6_data *d = container_of(to_delayed_work(work), struct r6_data, watchdog);

    mutex_lock(&d->lock);
    if (d->fault || (d->policy.mode != R6_AUTO &&
        (time_after_eq(jiffies, d->expires) || r6_control_step(d, false)))) {
        dev_warn_ratelimited(&d->wdev->dev, "Cooling session ended, restoring Auto\n");
        r6_release_control(d);
    }
    if (d->policy.mode != R6_AUTO || d->fault)
        schedule_delayed_work(&d->watchdog, HZ);
    mutex_unlock(&d->lock);
}

static ssize_t chassis_control_show(struct device *dev,
                                    struct device_attribute *attr, char *buf)
{
    struct r6_data *d = dev_get_drvdata(dev);
    static const char * const names[] = { "auto", "manual", "fixed", "curve" };
    ssize_t n;

    mutex_lock(&d->lock);
    n = sysfs_emit(buf, "%s\n", d->fault ? "fault" : d->testing ? "test" :
                   names[d->policy.mode]);
    mutex_unlock(&d->lock);
    return n;
}

static ssize_t chassis_control_store(struct device *dev, struct device_attribute *attr,
                                     const char *buf, size_t count)
{
    struct r6_data *d = dev_get_drvdata(dev);
    struct r6_policy p = {};
    int ret = 0;
    bool start;
    char extra;

    if (count > 64 || memchr(buf, '\0', count))
        return -EINVAL;
    mutex_lock(&d->lock);
    if (d->testing || d->suspended) {
        ret = -EBUSY;
        goto done;
    }
    if (sysfs_streq(buf, "auto")) {
        ret = r6_release_control(d);
        goto done;
    }
    if (d->fault) {
        ret = -EIO;
        goto done;
    }
    start = d->policy.mode == R6_AUTO;
    if (!start && time_after_eq(jiffies, d->expires)) {
        r6_release_control(d);
        ret = -ETIME;
        goto done;
    }
    if (sysfs_streq(buf, "keep")) {
        if (start)
            ret = -ENODEV;
        else
            d->expires = jiffies + 8 * HZ;
        goto done;
    }
    if (sscanf(buf, "manual %3d %3d %c", &p.percent[0], &p.percent[1], &extra) == 2)
        p.mode = R6_MANUAL;
    else if (sscanf(buf, "fixed %3d %c", &p.percent[0], &extra) == 1) {
        p.mode = R6_FIXED;
        p.percent[1] = p.percent[0];
    } else if (sscanf(buf, "curve %2d %2d %2d %2d %2d %2d %2d %2d %2d %2d %2d %2d %c",
                      &p.cpu[0], &p.cpu[1], &p.cpu[2], &p.ambient[0], &p.ambient[1],
                      &p.ambient[2], &p.top_cpu[0], &p.top_cpu[1], &p.top_cpu[2],
                      &p.top_ambient[0], &p.top_ambient[1], &p.top_ambient[2], &extra) == 12) {
        p.mode = R6_CURVE;
        p.split = 1;
    } else if (sscanf(buf, "curve %2d %2d %2d %2d %2d %2d %c",
                      &p.cpu[0], &p.cpu[1], &p.cpu[2], &p.ambient[0],
                      &p.ambient[1], &p.ambient[2], &extra) == 6)
        p.mode = R6_CURVE;
    if (!r6_valid_policy(&p)) {
        ret = -EINVAL;
        goto done;
    }
    d->policy = p;
    if (start)
        d->spinup = jiffies + 5 * HZ;
    ret = r6_control_step(d, start);
    if (ret)
        r6_release_control(d);
    else
        d->expires = jiffies + 8 * HZ;
done:
    if (d->policy.mode != R6_AUTO || d->fault)
        schedule_delayed_work(&d->watchdog, HZ);
    mutex_unlock(&d->lock);
    return ret ? ret : count;
}
static DEVICE_ATTR_RW(chassis_control);

static void r6_stop(void *arg)
{
    struct r6_data *d = arg;

    cancel_delayed_work_sync(&d->watchdog);
    mutex_lock(&d->lock);
    if (r6_release_control(d))
        dev_err(&d->wdev->dev, "Failed to verify chassis mode on removal\n");
    mutex_unlock(&d->lock);
}

static int r6_suspend(struct device *dev)
{
    struct r6_data *d = dev_get_drvdata(dev);
    int ret;

    mutex_lock(&d->lock);
    ret = d->testing ? -EBUSY : r6_release_control(d);
    d->suspended = !ret;
    mutex_unlock(&d->lock);
    return ret;
}

static int r6_resume(struct device *dev)
{
    struct r6_data *d = dev_get_drvdata(dev);

    mutex_lock(&d->lock);
    d->suspended = false;
    mutex_unlock(&d->lock);
    return 0;
}
static DEFINE_SIMPLE_DEV_PM_OPS(r6_pm, r6_suspend, r6_resume);


/* R6 BIOS 1.0.23 WMAX(4): LE zone mask, BGR, volatile state.
 * Firmware reads DWORDs up through offset 7. Zero-pad those reads.
 * A zero result acknowledges dispatch only. No LED readback exists here.
 */
static ssize_t alienfx_store(struct device *dev, struct device_attribute *attr,
                             const char *buf, size_t count)
{
    struct r6_data *d = dev_get_drvdata(dev);
    u8 rgb[3], args[12] = {};
    struct acpi_buffer input = { sizeof(args), args };
    struct acpi_buffer output = { ACPI_ALLOCATE_BUFFER, NULL };
    union acpi_object *result;
    acpi_status status;
    int ret = -EBUSY;

    if (count != 9 || buf[1] != ' ' || buf[8] != '\n' ||
        (buf[0] != '1' && buf[0] != '2' && buf[0] != '4' && buf[0] != '7') ||
        hex2bin(rgb, buf + 2, 3))
        return -EINVAL;

    args[0] = buf[0] - '0';
    args[4] = DIV_ROUND_CLOSEST(rgb[2] * 14, 255);
    args[5] = DIV_ROUND_CLOSEST(rgb[1] * 14, 255);
    args[6] = DIV_ROUND_CLOSEST(rgb[0] * 14, 255);
    args[7] = 0xff; /* SAVF = 0, do not write CMOS */

    mutex_lock(&d->lock);
    if (!d->testing && !d->suspended && !d->fault) {
        status = wmidev_evaluate_method(d->wdev, 0, 4, &input, &output);
        result = output.pointer;
        ret = ACPI_SUCCESS(status) && result && result->type == ACPI_TYPE_INTEGER &&
              !result->integer.value ? 0 : -EIO;
        kfree(result);
    }
    mutex_unlock(&d->lock);
    if (ret)
        return ret;
    return count;
}
static DEVICE_ATTR_WO(alienfx);

static struct attribute *boost_attrs[] = {
    &dev_attr_alienfx.attr,
    &dev_attr_chassis_control.attr,
    &dev_attr_chassis_test.attr, &dev_attr_chassis_boost.attr, &dev_attr_cooling_snapshot.attr, NULL
};
static const struct attribute_group boost_group = { .attrs = boost_attrs };

static int r6_read(struct r6_data *data, u8 op, u8 channel, u64 *value)
{
    int ret;

    mutex_lock(&data->lock);
    ret = r6_read_locked(data, op, channel, value);
    mutex_unlock(&data->lock);
    return ret;
}

static umode_t r6_visible(const void *drvdata,
                         enum hwmon_sensor_types type,
                         u32 attr, int channel)
{
    switch (type) {
    case hwmon_temp:
        return channel < 2 &&
               (attr == hwmon_temp_input ||
                attr == hwmon_temp_label) ? 0444 : 0;

    case hwmon_fan:
        return channel < 3 &&
               (attr == hwmon_fan_input ||
                attr == hwmon_fan_label) ? 0444 : 0;

    case hwmon_pwm:
        return channel < 3 &&
               attr == hwmon_pwm_input ? 0444 : 0;

    default:
        return 0;
    }
}

static int r6_hwmon_read(struct device *dev,
                         enum hwmon_sensor_types type,
                         u32 attr, int channel, long *val)
{
    struct r6_data *data = dev_get_drvdata(dev);
    u64 value;
    int ret;

    switch (type) {
    case hwmon_temp:
        if (channel < 0 || channel >= 2 ||
            attr != hwmon_temp_input)
            return -EOPNOTSUPP;

        ret = r6_read(data, 0x02, channel + 4, &value);
        if (ret)
            return ret;
        if (value > 150)
            return -ERANGE;

        *val = value * 1000;
        return 0;

    case hwmon_fan:
        if (channel < 0 || channel >= 3 ||
            attr != hwmon_fan_input)
            return -EOPNOTSUPP;

        ret = r6_read(data, 0x03, channel + 5, &value);
        if (ret)
            return ret;
        if (value > 30000)
            return -ERANGE;

        *val = value;
        return 0;

    case hwmon_pwm:
        if (channel < 0 || channel >= 3 ||
            attr != hwmon_pwm_input)
            return -EOPNOTSUPP;

        ret = r6_read(data, 0x04, channel + 5, &value);
        if (ret)
            return ret;
        if (value > 100)
            return -ERANGE;

        *val = (value * 255 + 50) / 100;
        return 0;

    default:
        return -EOPNOTSUPP;
    }
}

static int r6_read_string(struct device *dev,
                          enum hwmon_sensor_types type,
                          u32 attr, int channel,
                          const char **str)
{
    static const char * const fan_labels[] = {
        "CPU Cooler",
        "Front Intake",
        "Top Exhaust",
    };

    static const char * const temp_labels[] = {
        "CPU (firmware)",
        "Case Ambient",
    };

    if (type == hwmon_fan && attr == hwmon_fan_label &&
        channel >= 0 && channel < 3) {
        *str = fan_labels[channel];
        return 0;
    }

    if (type == hwmon_temp && attr == hwmon_temp_label &&
        channel >= 0 && channel < 2) {
        *str = temp_labels[channel];
        return 0;
    }

    return -EOPNOTSUPP;
}

static const struct hwmon_ops r6_hwmon_ops = {
    .is_visible = r6_visible,
    .read = r6_hwmon_read,
    .read_string = r6_read_string,
};

static const struct hwmon_channel_info * const r6_info[] = {
    HWMON_CHANNEL_INFO(temp,
        HWMON_T_INPUT | HWMON_T_LABEL,
        HWMON_T_INPUT | HWMON_T_LABEL),

    HWMON_CHANNEL_INFO(fan,
        HWMON_F_INPUT | HWMON_F_LABEL,
        HWMON_F_INPUT | HWMON_F_LABEL,
        HWMON_F_INPUT | HWMON_F_LABEL),

    HWMON_CHANNEL_INFO(pwm,
        HWMON_PWM_INPUT,
        HWMON_PWM_INPUT,
        HWMON_PWM_INPUT),

    NULL
};

static const struct hwmon_chip_info r6_chip_info = {
    .ops = &r6_hwmon_ops,
    .info = r6_info,
};

static int r6_probe(struct wmi_device *wdev,
                    const void *context)
{
    struct r6_data *data;
    struct device *hwmon;
    int ret;

    data = devm_kzalloc(&wdev->dev,
                        sizeof(*data), GFP_KERNEL);

    if (!data)
        return -ENOMEM;

    dev_set_drvdata(&wdev->dev, data);
    data->wdev = wdev;
    mutex_init(&data->lock);
    INIT_DELAYED_WORK(&data->watchdog, r6_watchdog);
    ret = devm_add_action_or_reset(&wdev->dev, r6_stop, data);
    if (ret)
        return ret;

    hwmon = devm_hwmon_device_register_with_info(
        &wdev->dev,
        "aurora_r6",
        data,
        &r6_chip_info,
        NULL);

    if (IS_ERR(hwmon))
        return PTR_ERR(hwmon);

    dev_info(&wdev->dev,
        "Aurora R6 HWMon v0.6.0 registered\n");

    dev_info(&wdev->dev,
        "Chassis boost available on explicit request\n");

    return devm_device_add_group(&wdev->dev, &boost_group);
}

static const struct wmi_device_id r6_ids[] = {
    { .guid_string = R6_GUID },
    { }
};

static struct wmi_driver r6_driver = {
    .driver = {
        .name = "aurora-r6-hwmon",
        .pm = pm_sleep_ptr(&r6_pm),
    },
    .id_table = r6_ids,
    .probe = r6_probe,
};

static int __init r6_init(void)
{
    if (!dmi_match(DMI_SYS_VENDOR, "Alienware") ||
        !dmi_match(DMI_PRODUCT_NAME, "Alienware Aurora R6") ||
        !dmi_match(DMI_BOARD_NAME, "07HV66") ||
        !dmi_match(DMI_BIOS_VERSION, "1.0.23")) {
        pr_err("aurora_r6: Unsupported hardware or BIOS\n");
        return -ENODEV;
    }

    return wmi_driver_register(&r6_driver);
}

static void __exit r6_exit(void)
{
    wmi_driver_unregister(&r6_driver);
}

module_init(r6_init);
module_exit(r6_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Alienware Aurora R6 hardware monitoring driver");
MODULE_VERSION("0.6.0");

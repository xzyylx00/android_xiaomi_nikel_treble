// SPDX-License-Identifier: GPL-2.0
/* Copyright 2018 Marty E. Plummer <hanetzer@startmail.com> */
/* Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org> */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/reset.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>

#include "panfrost_device.h"
#include "panfrost_devfreq.h"
#include "panfrost_features.h"
#include "panfrost_issues.h"
#include "panfrost_gpu.h"
#include "panfrost_job.h"
#include "panfrost_mmu.h"
#include "panfrost_perfcnt.h"

#define PF_STAGE(pfdev, name, ret) \
	dev_info((pfdev)->dev, "panfrost: stage %s ret=%d%s\n", \
		 (name), (ret), (ret) == -EPROBE_DEFER ? " (EPROBE_DEFER)" : "")

/*
 * -EPROBE_DEFER from a regulator lookup normally means "the provider is not
 * ready yet, probe again later".  On MT6797 the GPU buck itself (FAN53555 or
 * RT5735) can be missing from this kernel entirely, while platform_ops already
 * programmed a fallback rail; continuing is what keeps the GPU from deferring
 * forever.  Such a deferral must still be visible: report the supply, the error
 * and the caller once per probe, and warn loudly once the same deferral has
 * been seen more than PANFROST_DEFER_LIMIT times.  The counters are module
 * state; they are not reset by the fallback, so repeated deferrals keep being
 * reported (and start over only when the module is reloaded).
 */
#define PANFROST_DEFER_LIMIT	5

static unsigned int panfrost_opp_defer_count;
static unsigned int panfrost_bulk_defer_count;

/*
 * One retry of the power-domain attach/power-on sequence is allowed, but only
 * when it cannot cost another full ACK wait.  The Mediatek genpd driver polls
 * the power-on ACK for MTK_POLL_TIMEOUT (1 s on this tree) and only reports
 * -ETIMEDOUT after that window is spent.  On the Tianma unit the SPM status
 * registers are identical to their pre-power-on values, i.e. the domain never
 * began to power, so a retry would just repeat the wait.  A full-window ACK
 * timeout is therefore always treated as permanent and fails fast; the same
 * timeout is retried once only if the poll window was short (e.g. the genpd
 * owner lowers MTK_POLL_TIMEOUT, which makes the retry cheap).
 */
#define PANFROST_PM_ACK_MAX_WAIT_MS	900

static const char *panfrost_supply_list(struct panfrost_device *pfdev,
					char *buf, size_t size)
{
	int i;
	size_t len = 0;

	if (!pfdev->comp->num_supplies || !pfdev->comp->supply_names) {
		scnprintf(buf, size, "none");
		return buf;
	}

	buf[0] = '\0';
	for (i = 0; i < pfdev->comp->num_supplies; i++)
		len += scnprintf(buf + len, size - len, "%s\"%s\"",
				 i ? ", " : "", pfdev->comp->supply_names[i]);

	return buf;
}

static void panfrost_note_deferred_supply(struct panfrost_device *pfdev,
					  const char *caller, int ret,
					  unsigned int *nr_defer)
{
	char supplies[160];

	(*nr_defer)++;
	dev_info(pfdev->dev,
		 "panfrost: %s: supply [%s] deferred (error %d, probe %u/%d); platform fallback active, but on MT6797 that rail (MT6351 BUCK_VGPU) is a DIFFERENT rail and cannot feed the MFG power switch\n",
		 caller, panfrost_supply_list(pfdev, supplies, sizeof(supplies)), ret,
		 *nr_defer, PANFROST_DEFER_LIMIT);

	if (*nr_defer > PANFROST_DEFER_LIMIT)
		dev_warn(pfdev->dev,
			 "panfrost: WARNING: supply [%s] still deferred after %u probes (error %d, caller %s); on MT6797 this means the board has no FAN53555/RT5735 GPU buck driver, so MFG power-on cannot succeed until one appears\n",
			 panfrost_supply_list(pfdev, supplies, sizeof(supplies)),
			 *nr_defer, ret, caller);
}

static int panfrost_reset_init(struct panfrost_device *pfdev)
{
	int ret;

	pfdev->rstc = devm_reset_control_array_get_optional_exclusive(pfdev->dev);
	if (IS_ERR(pfdev->rstc)) {
		ret = PTR_ERR(pfdev->rstc);
		dev_err(pfdev->dev, "get reset failed %d\n", ret);
		PF_STAGE(pfdev, "reset_get", ret);
		return ret;
	}

	ret = reset_control_deassert(pfdev->rstc);
	PF_STAGE(pfdev, "reset_deassert", ret);
	return ret;
}

static void panfrost_reset_fini(struct panfrost_device *pfdev)
{
	/* A platform sequence owns the reset and runs with the domains still on. */
	if (pfdev->comp->platform_ops)
		return;

	reset_control_assert(pfdev->rstc);
}

static int panfrost_clk_init(struct panfrost_device *pfdev)
{
	int err;
	unsigned long rate;

	pfdev->clock = devm_clk_get(pfdev->dev, NULL);
	if (IS_ERR(pfdev->clock)) {
		dev_err(pfdev->dev, "get clock failed %ld\n", PTR_ERR(pfdev->clock));
		return PTR_ERR(pfdev->clock);
	}

	rate = clk_get_rate(pfdev->clock);
	dev_info(pfdev->dev, "clock rate = %lu\n", rate);

	if (!pfdev->comp->defer_core_clock) {
		err = clk_prepare_enable(pfdev->clock);
		if (err)
			return err;
	}

	pfdev->bus_clock = devm_clk_get_optional(pfdev->dev, "bus");
	if (IS_ERR(pfdev->bus_clock)) {
		dev_err(pfdev->dev, "get bus_clock failed %ld\n",
			PTR_ERR(pfdev->bus_clock));
		err = PTR_ERR(pfdev->bus_clock);
		goto disable_clock;
	}

	if (pfdev->bus_clock) {
		rate = clk_get_rate(pfdev->bus_clock);
		dev_info(pfdev->dev, "bus_clock rate = %lu\n", rate);

		err = clk_prepare_enable(pfdev->bus_clock);
		if (err)
			goto disable_clock;
	}

	return 0;

disable_clock:
	clk_disable_unprepare(pfdev->clock);

	return err;
}

static void panfrost_clk_fini(struct panfrost_device *pfdev)
{
	clk_disable_unprepare(pfdev->bus_clock);
	if (!pfdev->comp->defer_core_clock)
		clk_disable_unprepare(pfdev->clock);
}

static int panfrost_regulator_init(struct panfrost_device *pfdev)
{
	int ret, i;

	pfdev->regulators = devm_kcalloc(pfdev->dev, pfdev->comp->num_supplies,
					 sizeof(*pfdev->regulators),
					 GFP_KERNEL);
	if (!pfdev->regulators)
		return -ENOMEM;

	for (i = 0; i < pfdev->comp->num_supplies; i++)
		pfdev->regulators[i].supply = pfdev->comp->supply_names[i];

	dev_info(pfdev->dev, "panfrost: bulk regulator get begin (%d supplies)\n",
		 pfdev->comp->num_supplies);
	ret = devm_regulator_bulk_get(pfdev->dev,
				      pfdev->comp->num_supplies,
				      pfdev->regulators);
	PF_STAGE(pfdev, "bulk_regulator_get", ret);
	if (ret < 0) {
		if (ret == -EPROBE_DEFER && pfdev->comp->platform_ops)
			panfrost_note_deferred_supply(pfdev,
				"regulator_init/bulk_regulator_get",
				ret,
				&panfrost_bulk_defer_count);
		/*
		 * MT6797 platform_ops owns the rail through its power_early
		 * sequence (FAN53555 when present, MT6351 BUCK_VGPU otherwise).
		 * A missing/deferred generic "mali" supply must not wedge
		 * Panfrost probe in an endless EPROBE_DEFER loop there.
		 */
		if ((ret == -EPROBE_DEFER || ret == -ENODEV) &&
		    pfdev->comp->platform_ops) {
			dev_warn(pfdev->dev,
				 "panfrost: generic bulk regulator unavailable (%d), platform rail fallback active\n",
				 ret);
			pfdev->regulators = NULL;
			return 0;
		}
		if (ret != -EPROBE_DEFER)
			dev_err(pfdev->dev, "failed to get regulators: %d\n",
				ret);
		return ret;
	}
	/*
	 * Positive counterpart of the deferred-supply log above, and the line
	 * to look for once the RT5735 buck driver lands: the board's real GPU
	 * buck provider is present, so the generic supply is used and the
	 * platform rail fallback (only MT6797 has one) is not.
	 */
	if (pfdev->comp->platform_ops) {
		char supplies[160];

		dev_info(pfdev->dev,
			 "panfrost: regulator_init/bulk_regulator_get: supply [%s] bound; GPU buck provider present, platform rail fallback not used\n",
			 panfrost_supply_list(pfdev, supplies, sizeof(supplies)));
	}

	ret = regulator_bulk_enable(pfdev->comp->num_supplies,
				    pfdev->regulators);
	PF_STAGE(pfdev, "bulk_regulator_enable", ret);
	if (ret < 0) {
		dev_err(pfdev->dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}

	return 0;
}

static void panfrost_regulator_fini(struct panfrost_device *pfdev)
{
	if (!pfdev->regulators)
		return;

	regulator_bulk_disable(pfdev->comp->num_supplies, pfdev->regulators);
}

static void panfrost_pm_domain_fini(struct panfrost_device *pfdev)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(pfdev->pm_domain_devs); i++) {
		if (!pfdev->pm_domain_devs[i])
			break;

		if (pfdev->pm_domain_links[i]) {
			device_link_del(pfdev->pm_domain_links[i]);
			pfdev->pm_domain_links[i] = NULL;
		}

		dev_pm_domain_detach(pfdev->pm_domain_devs[i], true);
		/* Allow a retry to re-attach from a clean state. */
		pfdev->pm_domain_devs[i] = NULL;
	}
}

static int panfrost_pm_domain_link_err(struct panfrost_device *pfdev, int i)
{
	struct device *domain = pfdev->pm_domain_devs[i];
	int err = 0;

	/*
	 * device_link_add() only returns NULL, it carries no errno.  With
	 * DL_FLAG_RPM_ACTIVE it fails when the supplier cannot be runtime
	 * resumed, and the runtime PM core records that exact reason in
	 * power.runtime_error (here: -ETIMEDOUT when the MFG power-on ACK
	 * never arrives).  Prefer the real reason over inventing "no such
	 * device"; fall back to -ENOLINK when the link failed for a reason
	 * that is not the supplier's runtime resume.
	 */
#ifdef CONFIG_PM
	err = domain->power.runtime_error;
#endif

	return err ?: -ENOLINK;
}

/*
 * On failure @fail_ms is set to how long the failing attach/link step took, so
 * the retry policy can tell a cheap link race from a spent power-on ACK poll.
 */
static int panfrost_pm_domain_init_once(struct panfrost_device *pfdev,
					s64 *fail_ms)
{
	int err;
	int i, num_domains;

	*fail_ms = 0;

	num_domains = of_count_phandle_with_args(pfdev->dev->of_node,
						 "power-domains",
						 "#power-domain-cells");
	dev_info(pfdev->dev, "panfrost: pm_domain count=%d expected=%d\n",
		 num_domains, pfdev->comp->num_pm_domains);

	/*
	 * Single domain is handled by the core, and, if only a single power
	 * the power domain is requested, the property is optional.
	 */
	if (num_domains < 2 && pfdev->comp->num_pm_domains < 2)
		return 0;

	if (num_domains != pfdev->comp->num_pm_domains) {
		dev_err(pfdev->dev,
			"Incorrect number of power domains: %d provided, %d needed\n",
			num_domains, pfdev->comp->num_pm_domains);
		return -EINVAL;
	}

	if (WARN(num_domains > ARRAY_SIZE(pfdev->pm_domain_devs),
			"Too many supplies in compatible structure.\n"))
		return -EINVAL;

	for (i = 0; i < num_domains; i++) {
		ktime_t step = ktime_get();

		pfdev->pm_domain_devs[i] =
			dev_pm_domain_attach_by_name(pfdev->dev,
					pfdev->comp->pm_domain_names[i]);
		if (IS_ERR_OR_NULL(pfdev->pm_domain_devs[i])) {
			err = PTR_ERR(pfdev->pm_domain_devs[i]) ? : -ENODATA;
			pfdev->pm_domain_devs[i] = NULL;
			*fail_ms = ktime_to_ms(ktime_sub(ktime_get(), step));
			dev_err(pfdev->dev,
				"failed to get pm-domain %s(%d): %d\n",
				pfdev->comp->pm_domain_names[i], i, err);
			PF_STAGE(pfdev, "pm_domain_attach", err);
			goto err;
		}
		dev_info(pfdev->dev, "panfrost: pm_domain[%d] %s attached\n",
			 i, pfdev->comp->pm_domain_names[i]);

		pfdev->pm_domain_links[i] = device_link_add(pfdev->dev,
				pfdev->pm_domain_devs[i], DL_FLAG_PM_RUNTIME |
				DL_FLAG_STATELESS | DL_FLAG_RPM_ACTIVE);
		if (!pfdev->pm_domain_links[i]) {
			err = panfrost_pm_domain_link_err(pfdev, i);
			*fail_ms = ktime_to_ms(ktime_sub(ktime_get(), step));
			dev_err(pfdev->dev,
				"panfrost: device link for power-domain \"%s\" (index %d, supplier %s) failed: %d%s\n",
				pfdev->comp->pm_domain_names[i], i,
				dev_name(pfdev->pm_domain_devs[i]), err,
				err == -ENOLINK ?
				" (device_link_add returned NULL)" :
				" (supplier runtime resume failed)");
			PF_STAGE(pfdev, "pm_domain_link", err);
			goto err;
		}
	}

	return 0;

err:
	panfrost_pm_domain_fini(pfdev);
	return err;
}

/*
 * Decide whether one retry of the attach/power sequence is justified.
 *
 * Permanent failures (bad DT description, missing node) are never retried;
 * -EPROBE_DEFER belongs to the driver core.  -ETIMEDOUT is the genpd ACK poll
 * expiring: it is only reported after the supplier's whole poll window, so a
 * 1 s timeout means the domain made no progress (the Tianma case) and is
 * treated as permanent; a short window (genpd timeout lowered) is retried once.
 * Failures that never spent the ACK window (-ENOLINK from a dependency race,
 * transient clock/bus errors) are plausibly transient and get one retry.
 */
static bool panfrost_pm_domain_should_retry(int err, s64 elapsed_ms,
					    const char **reason)
{
	switch (err) {
	case -ENODEV:
	case -ENODATA:
	case -EINVAL:
		*reason = "permanent DT/attach error";
		return false;
	case -ETIMEDOUT:
		if (elapsed_ms < PANFROST_PM_ACK_MAX_WAIT_MS) {
			*reason = "power-on ACK wait was short, rail may still be settling";
			return true;
		}
		*reason = "power-on ACK never arrived within the full poll window, so no progress was reported and a retry would only repeat the same wait";
		return false;
	case -EIO:
	case -EAGAIN:
	case -EBUSY:
		/*
		 * Also only when cheap: a long failing step means a supplier
		 * poll already expired, so the failure is in the same class as
		 * a full-window ACK timeout and must fail fast.
		 */
		if (elapsed_ms >= PANFROST_PM_ACK_MAX_WAIT_MS) {
			*reason = "transient-looking error but the failing step already spent the ACK poll window";
			return false;
		}
		*reason = "transient clock/bus error";
		return true;
	case -ENOLINK:
		/*
		 * A link failure without a supplier runtime error means the link
		 * graph rejected the dependency; that can clear once the
		 * supplier finishes probing, so it is worth one retry.
		 */
		if (elapsed_ms < 50) {
			*reason = "device-link dependency race, supplier never entered its resume path";
			return true;
		}
		*reason = "device link failed after the supplier spent time in its resume path";
		return false;
	default:
		*reason = "unrecognised error, treated as permanent";
		return false;
	}
}

static int panfrost_pm_domain_init(struct panfrost_device *pfdev)
{
	const char *reason = "not retryable";
	s64 fail_ms;
	int err, ret;

	err = panfrost_pm_domain_init_once(pfdev, &fail_ms);
	if (!err)
		return 0;

	/* A deferred provider is not a failure: the driver core will re-probe. */
	if (err == -EPROBE_DEFER)
		return err;

	if (!panfrost_pm_domain_should_retry(err, fail_ms, &reason)) {
		dev_warn(pfdev->dev,
			 "panfrost: power-domain attach/power failed (%d), failing step took %lld ms, not retrying: %s\n",
			 err, fail_ms, reason);
		return err;
	}

	dev_warn(pfdev->dev,
		 "panfrost: power-domain attach/power failed (%d), failing step took %lld ms, retrying once: %s\n",
		 err, fail_ms, reason);
	msleep(20);

	ret = panfrost_pm_domain_init_once(pfdev, &fail_ms);
	if (!ret) {
		dev_info(pfdev->dev,
			 "panfrost: power-domain attach/power succeeded on retry\n");
		return 0;
	}

	dev_err(pfdev->dev,
		"panfrost: power-domain attach/power retry failed (%d), giving up\n",
		ret);
	return ret;
}

int panfrost_device_init(struct panfrost_device *pfdev)
{
	int err;

	mutex_init(&pfdev->sched_lock);
	INIT_LIST_HEAD(&pfdev->scheduled_jobs);
	INIT_LIST_HEAD(&pfdev->as_lru_list);

	spin_lock_init(&pfdev->as_lock);

	if (pfdev->comp->platform_ops) {
		err = pfdev->comp->platform_ops->power_early(pfdev);
		PF_STAGE(pfdev, "power_early", err);
		if (err)
			return err;
	}

	err = panfrost_clk_init(pfdev);
	PF_STAGE(pfdev, "clk_init", err);
	if (err) {
		dev_err(pfdev->dev, "clk init failed %d\n", err);
		return err;
	}

	err = panfrost_devfreq_init(pfdev);
	PF_STAGE(pfdev, "devfreq_init", err);
	if (err == -EPROBE_DEFER && pfdev->comp->platform_ops) {
		panfrost_note_deferred_supply(pfdev, "devfreq_init", err,
					      &panfrost_opp_defer_count);
		/*
		 * A missing or late OPP regulator must not defer the whole GPU
		 * on MT6797: platform_ops already programmed the MT6351 rail in
		 * power_early().  Continue without devfreq/OPP for this probe.
		 */
		dev_warn(pfdev->dev,
			 "panfrost: devfreq OPP regulator deferred, platform rail fallback active\n");
		err = 0;
	}
	if (err) {
		if (err != -EPROBE_DEFER)
			dev_err(pfdev->dev, "devfreq init failed %d\n", err);
		goto out_clk;
	}
	dev_info(pfdev->dev, "panfrost: opp_of_table_added=%d\n",
		 pfdev->pfdevfreq.opp_of_table_added);

	/* OPP will handle regulators */
	if (!pfdev->pfdevfreq.opp_of_table_added) {
		err = panfrost_regulator_init(pfdev);
		PF_STAGE(pfdev, "regulator_init", err);
		if (err)
			goto out_devfreq;
	}

	err = panfrost_reset_init(pfdev);
	PF_STAGE(pfdev, "reset_init", err);
	if (err) {
		dev_err(pfdev->dev, "reset init failed %d\n", err);
		goto out_regulator;
	}

	err = panfrost_pm_domain_init(pfdev);
	PF_STAGE(pfdev, "pm_domain_init", err);
	if (err)
		goto out_reset;

	if (pfdev->comp->platform_ops) {
		err = pfdev->comp->platform_ops->power_late(pfdev);
		PF_STAGE(pfdev, "power_late", err);
		if (err)
			goto out_pm_domain;
	}

	pfdev->iomem = devm_platform_ioremap_resource(pfdev->pdev, 0);
	if (IS_ERR(pfdev->iomem)) {
		err = PTR_ERR(pfdev->iomem);
		PF_STAGE(pfdev, "ioremap", err);
		goto out_pm_domain;
	}
	dev_info(pfdev->dev, "panfrost: ioremap ok\n");

	err = panfrost_gpu_init(pfdev);
	PF_STAGE(pfdev, "gpu_init", err);
	if (err)
		goto out_pm_domain;

	err = panfrost_mmu_init(pfdev);
	PF_STAGE(pfdev, "mmu_init", err);
	if (err)
		goto out_gpu;

	err = panfrost_job_init(pfdev);
	PF_STAGE(pfdev, "job_init", err);
	if (err)
		goto out_mmu;

	err = panfrost_perfcnt_init(pfdev);
	PF_STAGE(pfdev, "perfcnt_init", err);
	if (err)
		goto out_job;

	return 0;
out_job:
	panfrost_job_fini(pfdev);
out_mmu:
	panfrost_mmu_fini(pfdev);
out_gpu:
	panfrost_gpu_fini(pfdev);
out_pm_domain:
	/*
	 * Mirror panfrost_device_fini(): the platform "early" sequence must
	 * run while the GPU domains and BG3D clock are still on, and the rail
	 * is only cut after the domains have been powered off.  Touching the
	 * MFGSYS registers (or dropping VGPU) in the wrong order while the
	 * domains are off wedges the MT6797.
	 */
	if (pfdev->comp->platform_ops)
		pfdev->comp->platform_ops->unpower_early(pfdev);
	panfrost_pm_domain_fini(pfdev);
out_reset:
	panfrost_reset_fini(pfdev);
out_regulator:
	panfrost_regulator_fini(pfdev);
out_devfreq:
	panfrost_devfreq_fini(pfdev);
out_clk:
	panfrost_clk_fini(pfdev);
	if (pfdev->comp->platform_ops)
		pfdev->comp->platform_ops->unpower_late(pfdev);
	return err;
}

void panfrost_device_fini(struct panfrost_device *pfdev)
{
	panfrost_perfcnt_fini(pfdev);
	panfrost_job_fini(pfdev);
	panfrost_mmu_fini(pfdev);
	panfrost_gpu_fini(pfdev);
	if (pfdev->comp->platform_ops)
		pfdev->comp->platform_ops->unpower_early(pfdev);
	panfrost_pm_domain_fini(pfdev);
	panfrost_reset_fini(pfdev);
	panfrost_devfreq_fini(pfdev);
	panfrost_regulator_fini(pfdev);
	panfrost_clk_fini(pfdev);
	if (pfdev->comp->platform_ops)
		pfdev->comp->platform_ops->unpower_late(pfdev);
}

#define PANFROST_EXCEPTION(id) \
	[DRM_PANFROST_EXCEPTION_ ## id] = { \
		.name = #id, \
	}

struct panfrost_exception_info {
	const char *name;
};

static const struct panfrost_exception_info panfrost_exception_infos[] = {
	PANFROST_EXCEPTION(OK),
	PANFROST_EXCEPTION(DONE),
	PANFROST_EXCEPTION(INTERRUPTED),
	PANFROST_EXCEPTION(STOPPED),
	PANFROST_EXCEPTION(TERMINATED),
	PANFROST_EXCEPTION(KABOOM),
	PANFROST_EXCEPTION(EUREKA),
	PANFROST_EXCEPTION(ACTIVE),
	PANFROST_EXCEPTION(JOB_CONFIG_FAULT),
	PANFROST_EXCEPTION(JOB_POWER_FAULT),
	PANFROST_EXCEPTION(JOB_READ_FAULT),
	PANFROST_EXCEPTION(JOB_WRITE_FAULT),
	PANFROST_EXCEPTION(JOB_AFFINITY_FAULT),
	PANFROST_EXCEPTION(JOB_BUS_FAULT),
	PANFROST_EXCEPTION(INSTR_INVALID_PC),
	PANFROST_EXCEPTION(INSTR_INVALID_ENC),
	PANFROST_EXCEPTION(INSTR_TYPE_MISMATCH),
	PANFROST_EXCEPTION(INSTR_OPERAND_FAULT),
	PANFROST_EXCEPTION(INSTR_TLS_FAULT),
	PANFROST_EXCEPTION(INSTR_BARRIER_FAULT),
	PANFROST_EXCEPTION(INSTR_ALIGN_FAULT),
	PANFROST_EXCEPTION(DATA_INVALID_FAULT),
	PANFROST_EXCEPTION(TILE_RANGE_FAULT),
	PANFROST_EXCEPTION(ADDR_RANGE_FAULT),
	PANFROST_EXCEPTION(IMPRECISE_FAULT),
	PANFROST_EXCEPTION(OOM),
	PANFROST_EXCEPTION(OOM_AFBC),
	PANFROST_EXCEPTION(UNKNOWN),
	PANFROST_EXCEPTION(DELAYED_BUS_FAULT),
	PANFROST_EXCEPTION(GPU_SHAREABILITY_FAULT),
	PANFROST_EXCEPTION(SYS_SHAREABILITY_FAULT),
	PANFROST_EXCEPTION(GPU_CACHEABILITY_FAULT),
	PANFROST_EXCEPTION(TRANSLATION_FAULT_0),
	PANFROST_EXCEPTION(TRANSLATION_FAULT_1),
	PANFROST_EXCEPTION(TRANSLATION_FAULT_2),
	PANFROST_EXCEPTION(TRANSLATION_FAULT_3),
	PANFROST_EXCEPTION(TRANSLATION_FAULT_4),
	PANFROST_EXCEPTION(TRANSLATION_FAULT_IDENTITY),
	PANFROST_EXCEPTION(PERM_FAULT_0),
	PANFROST_EXCEPTION(PERM_FAULT_1),
	PANFROST_EXCEPTION(PERM_FAULT_2),
	PANFROST_EXCEPTION(PERM_FAULT_3),
	PANFROST_EXCEPTION(TRANSTAB_BUS_FAULT_0),
	PANFROST_EXCEPTION(TRANSTAB_BUS_FAULT_1),
	PANFROST_EXCEPTION(TRANSTAB_BUS_FAULT_2),
	PANFROST_EXCEPTION(TRANSTAB_BUS_FAULT_3),
	PANFROST_EXCEPTION(ACCESS_FLAG_0),
	PANFROST_EXCEPTION(ACCESS_FLAG_1),
	PANFROST_EXCEPTION(ACCESS_FLAG_2),
	PANFROST_EXCEPTION(ACCESS_FLAG_3),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_IN0),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_IN1),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_IN2),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_IN3),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_OUT0),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_OUT1),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_OUT2),
	PANFROST_EXCEPTION(ADDR_SIZE_FAULT_OUT3),
	PANFROST_EXCEPTION(MEM_ATTR_FAULT_0),
	PANFROST_EXCEPTION(MEM_ATTR_FAULT_1),
	PANFROST_EXCEPTION(MEM_ATTR_FAULT_2),
	PANFROST_EXCEPTION(MEM_ATTR_FAULT_3),
	PANFROST_EXCEPTION(MEM_ATTR_NONCACHE_0),
	PANFROST_EXCEPTION(MEM_ATTR_NONCACHE_1),
	PANFROST_EXCEPTION(MEM_ATTR_NONCACHE_2),
	PANFROST_EXCEPTION(MEM_ATTR_NONCACHE_3),
};

const char *panfrost_exception_name(u32 exception_code)
{
	if (WARN_ON(exception_code >= ARRAY_SIZE(panfrost_exception_infos) ||
		    !panfrost_exception_infos[exception_code].name))
		return "Unknown exception type";

	return panfrost_exception_infos[exception_code].name;
}

bool panfrost_exception_needs_reset(const struct panfrost_device *pfdev,
				    u32 exception_code)
{
	/* If an occlusion query write causes a bus fault on affected GPUs,
	 * future fragment jobs may hang. Reset to workaround.
	 */
	if (exception_code == DRM_PANFROST_EXCEPTION_JOB_BUS_FAULT)
		return panfrost_has_hw_issue(pfdev, HW_ISSUE_TTRX_3076);

	/* No other GPUs we support need a reset */
	return false;
}

void panfrost_device_reset(struct panfrost_device *pfdev)
{
	panfrost_gpu_soft_reset(pfdev);

	panfrost_gpu_power_on(pfdev);
	panfrost_mmu_reset(pfdev);
	panfrost_job_enable_interrupts(pfdev);
}

static int panfrost_device_resume(struct device *dev)
{
	struct panfrost_device *pfdev = dev_get_drvdata(dev);

	panfrost_device_reset(pfdev);
	panfrost_devfreq_resume(pfdev);

	return 0;
}

static int panfrost_device_suspend(struct device *dev)
{
	struct panfrost_device *pfdev = dev_get_drvdata(dev);

	if (!panfrost_job_is_idle(pfdev))
		return -EBUSY;

	panfrost_devfreq_suspend(pfdev);
	panfrost_gpu_power_off(pfdev);

	return 0;
}

EXPORT_GPL_RUNTIME_DEV_PM_OPS(panfrost_pm_ops, panfrost_device_suspend,
			      panfrost_device_resume, NULL);

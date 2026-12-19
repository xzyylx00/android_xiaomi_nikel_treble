// SPDX-License-Identifier: GPL-2.0
/*
 * nikel_charger - minimal TI BQ24296 charger for the Redmi Note 4 (nikel).
 *
 * The charger sits at i2c 0x6b on vendor i2c0 (Linux i2c-8, pads
 * GPIO37/38).  The bootloader leaves it configured (VREG 4.208 V, ICHG
 * 2.048 A) but its watchdog expires during boot and sets the watchdog
 * fault, which stops charging.  This driver:
 *
 *   - clears the fault bits (write-1-to-clear),
 *   - disables the watchdog,
 *   - caps the charge voltage at 4.2 V for third-party batteries,
 *   - makes sure charging is enabled (no OTG, no HIZ),
 *   - exposes status/online/limits through power_supply,
 *   - re-clears faults every few seconds in case the charger re-arms.
 *
 * It is intentionally small and lives in the ramdisk as a module; the
 * mainline bq24190 driver does not know this part.
 */

#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/power_supply.h>
#include <linux/workqueue.h>

#define BQ_REG_INPUT_SRC	0x00
#define BQ_REG_POWER_ON		0x01
#define BQ_REG_CURRENT		0x02
#define BQ_REG_VOLTAGE		0x04
#define BQ_REG_TIMER		0x05
#define BQ_REG_STATUS		0x08
#define BQ_REG_FAULT		0x09
#define BQ_REG_ID		0x0a

#define BQ_INPUT_HIZ		BIT(7)
#define BQ_POWER_ON_OTG		BIT(5)
#define BQ_POWER_ON_CHG		BIT(4)
#define BQ_TIMER_WDT_MASK	(3 << 4)
#define BQ_STATUS_VBUS_SHIFT	6
#define BQ_STATUS_CHRG_SHIFT	4
#define BQ_STATUS_PG		BIT(2)
#define BQ_FAULT_WDT		BIT(7)

#define BQ_VREG_BASE_UV	3504000
#define BQ_VREG_STEP_UV	   16000
/*
 * Third-party batteries are 4.2 V cells, while the stock high-voltage
 * battery is charged at 4.4 V.  BQ24296 programs VREG in 16 mV steps, so
 * 4.192 V is the highest setting that does not exceed 4.2 V.
 */
#define BQ_VREG_CAP_UV	4192000
#define BQ_ICHG_BASE_UA	 512000
#define BQ_ICHG_STEP_UA	  64000

struct nikel_chg {
	struct i2c_client *client;
	struct power_supply *psy;
	struct delayed_work work;
};

static int bq_rd(struct i2c_client *c, u8 reg)
{
	int v = i2c_smbus_read_byte_data(c, reg);

	return v < 0 ? v : v & 0xff;
}

static int bq_wr(struct i2c_client *c, u8 reg, u8 val)
{
	return i2c_smbus_write_byte_data(c, reg, val);
}

static void bq_clear_faults(struct nikel_chg *chg)
{
	bq_wr(chg->client, BQ_REG_FAULT, 0xff);
}

/*
 * Keep the charger's constant-voltage target below 4.2 V.  The stock
 * bootloader may configure the high-voltage 4.4 V setting for the original
 * battery; rewrite REG04 when it does not match the cap.
 */
static int bq_set_voltage_cap(struct nikel_chg *chg)
{
	struct i2c_client *c = chg->client;
	unsigned int idx = (BQ_VREG_CAP_UV - BQ_VREG_BASE_UV) /
			   BQ_VREG_STEP_UV;
	int v;

	if (idx > 0x3f)
		idx = 0x3f;

	v = bq_rd(c, BQ_REG_VOLTAGE);
	if (v < 0)
		return v;
	if ((((unsigned int)v >> 2) & 0x3f) == idx)
		return 0;

	return bq_wr(c, BQ_REG_VOLTAGE, (v & ~0xfc) | (idx << 2));
}

static void bq_work(struct work_struct *work)
{
	struct nikel_chg *chg = container_of(to_delayed_work(work),
					     struct nikel_chg, work);
	int fault = bq_rd(chg->client, BQ_REG_FAULT);

	if (fault > 0 && (fault & BQ_FAULT_WDT))
		bq_clear_faults(chg);

	if (bq_set_voltage_cap(chg) < 0)
		dev_warn_ratelimited(&chg->client->dev,
				     "bq24296: failed to enforce 4.192 V charge cap\n");

	schedule_delayed_work(&chg->work, msecs_to_jiffies(5000));
}

static int bq_get_property(struct power_supply *psy,
			   enum power_supply_property psp,
			   union power_supply_propval *val)
{
	struct nikel_chg *chg = power_supply_get_drvdata(psy);
	struct i2c_client *c = chg->client;
	int status, on, v;

	status = bq_rd(c, BQ_REG_STATUS);
	on = bq_rd(c, BQ_REG_INPUT_SRC);

	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		if (status < 0) {
			val->intval = POWER_SUPPLY_STATUS_UNKNOWN;
			break;
		}
		if (!(status & BQ_STATUS_PG)) {
			val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
			break;
		}
		switch ((status >> BQ_STATUS_CHRG_SHIFT) & 3) {
		case 0:
			val->intval = POWER_SUPPLY_STATUS_NOT_CHARGING;
			break;
		case 1:
		case 2:
			val->intval = POWER_SUPPLY_STATUS_CHARGING;
			break;
		default:
			val->intval = POWER_SUPPLY_STATUS_FULL;
			break;
		}
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = (status >= 0) && (status & BQ_STATUS_PG) &&
			      !(on >= 0 && (on & BQ_INPUT_HIZ));
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = 1;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		v = bq_rd(c, BQ_REG_VOLTAGE);
		val->intval = v < 0 ? 0 :
			BQ_VREG_BASE_UV + ((v >> 2) & 0x3f) * BQ_VREG_STEP_UV;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		v = bq_rd(c, BQ_REG_CURRENT);
		val->intval = v < 0 ? 0 :
			BQ_ICHG_BASE_UA + ((v >> 2) & 0x3f) * BQ_ICHG_STEP_UA;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		v = bq_rd(c, BQ_REG_FAULT);
		val->intval = (v > 0) ? POWER_SUPPLY_HEALTH_UNSPEC_FAILURE :
			POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = "bq24296";
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static enum power_supply_property bq_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_MODEL_NAME,
};

static const struct power_supply_desc bq_desc = {
	.name		= "bq24296",
	.type		= POWER_SUPPLY_TYPE_USB,
	.properties	= bq_props,
	.num_properties	= ARRAY_SIZE(bq_props),
	.get_property	= bq_get_property,
};

static int bq_probe(struct i2c_client *client)
{
	struct power_supply_config cfg = { };
	struct nikel_chg *chg;
	int id, v;

	id = bq_rd(client, BQ_REG_ID);
	if (id < 0) {
		dev_err(&client->dev, "id read failed: %d\n", id);
		return id;
	}
	dev_info(&client->dev, "bq24296 id=%#x\n", id);

	chg = devm_kzalloc(&client->dev, sizeof(*chg), GFP_KERNEL);
	if (!chg)
		return -ENOMEM;
	chg->client = client;

	/*
	 * Clear faults, disable the watchdog, then cap VREG before ensuring
	 * charging is enabled.  If the cap cannot be programmed, leave the
	 * charger disabled rather than risk overcharging a 4.2 V battery.
	 */
	bq_clear_faults(chg);
	v = bq_rd(client, BQ_REG_TIMER);
	if (v >= 0) {
		v &= ~BQ_TIMER_WDT_MASK;
		bq_wr(client, BQ_REG_TIMER, v);
	}
	if (bq_set_voltage_cap(chg) < 0) {
		v = bq_rd(client, BQ_REG_POWER_ON);
		if (v >= 0) {
			v &= ~BQ_POWER_ON_CHG;
			bq_wr(client, BQ_REG_POWER_ON, v);
		}
		return dev_err_probe(&client->dev, -EIO,
				     "cannot set 4.2 V charge voltage cap; charging disabled\n");
	}
	v = bq_rd(client, BQ_REG_POWER_ON);
	if (v >= 0) {
		v |= BQ_POWER_ON_CHG;
		v &= ~BQ_POWER_ON_OTG;
		bq_wr(client, BQ_REG_POWER_ON, v);
	}
	dev_info(&client->dev, "charge voltage capped at 4192 mV (<= 4.2 V)\n");

	cfg.drv_data = chg;
	cfg.fwnode = dev_fwnode(&client->dev);
	chg->psy = devm_power_supply_register(&client->dev, &bq_desc, &cfg);
	if (IS_ERR(chg->psy))
		return dev_err_probe(&client->dev, PTR_ERR(chg->psy),
				     "power_supply register failed\n");

	i2c_set_clientdata(client, chg);
	INIT_DELAYED_WORK(&chg->work, bq_work);
	schedule_delayed_work(&chg->work, msecs_to_jiffies(2000));

	dev_info(&client->dev, "bq24296 charger registered\n");
	return 0;
}

static void bq_remove(struct i2c_client *client)
{
	struct nikel_chg *chg = i2c_get_clientdata(client);

	cancel_delayed_work_sync(&chg->work);
}

static const struct i2c_device_id bq_id[] = {
	{ "bq24296", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, bq_id);

static const struct of_device_id bq_of_match[] = {
	{ .compatible = "nikel,bq24296" },
	{ }
};
MODULE_DEVICE_TABLE(of, bq_of_match);

static struct i2c_driver bq_driver = {
	.driver = {
		.name = "nikel-bq24296",
		.of_match_table = bq_of_match,
	},
	.probe = bq_probe,
	.remove = bq_remove,
	.id_table = bq_id,
};
module_i2c_driver(bq_driver);

MODULE_DESCRIPTION("Minimal bq24296 charger for nikel");
MODULE_LICENSE("GPL");

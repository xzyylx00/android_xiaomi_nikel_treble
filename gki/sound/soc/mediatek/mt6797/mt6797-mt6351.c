// SPDX-License-Identifier: GPL-2.0
//
// mt6797-mt6351.c  --  MT6797 MT6351 ALSA SoC machine driver
//
// Copyright (c) 2018 MediaTek Inc.
// Author: KaiChieh Chuang <kaichieh.chuang@mediatek.com>

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/gpio.h>
#include <linux/of.h>
#include <linux/module.h>
#include <linux/property.h>
#include <sound/jack.h>
#include <sound/soc.h>

#include "mt6797-afe-common.h"

SND_SOC_DAILINK_DEFS(playback_1,
	DAILINK_COMP_ARRAY(COMP_CPU("DL1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(playback_2,
	DAILINK_COMP_ARRAY(COMP_CPU("DL2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(playback_3,
	DAILINK_COMP_ARRAY(COMP_CPU("DL3")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(capture_1,
	DAILINK_COMP_ARRAY(COMP_CPU("UL1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(capture_2,
	DAILINK_COMP_ARRAY(COMP_CPU("UL2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(capture_3,
	DAILINK_COMP_ARRAY(COMP_CPU("UL3")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(capture_mono_1,
	DAILINK_COMP_ARRAY(COMP_CPU("UL_MONO_1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(hostless_lpbk,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless LPBK DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(hostless_speech,
	DAILINK_COMP_ARRAY(COMP_CPU("Hostless Speech DAI")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(primary_codec,
	DAILINK_COMP_ARRAY(COMP_CPU("ADDA")),
	DAILINK_COMP_ARRAY(COMP_CODEC(NULL, "mt6351-snd-codec-aif1")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(pcm1,
	DAILINK_COMP_ARRAY(COMP_CPU("PCM 1")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

SND_SOC_DAILINK_DEFS(pcm2,
	DAILINK_COMP_ARRAY(COMP_CPU("PCM 2")),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

static struct snd_soc_dai_link mt6797_mt6351_dai_links[] = {
	/* FE */
	{
		.name = "Playback_1",
		.stream_name = "Playback_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(playback_1),
	},
	{
		.name = "Playback_2",
		.stream_name = "Playback_2",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(playback_2),
	},
	{
		.name = "Playback_3",
		.stream_name = "Playback_3",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		SND_SOC_DAILINK_REG(playback_3),
	},
	{
		.name = "Capture_1",
		.stream_name = "Capture_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(capture_1),
	},
	{
		.name = "Capture_2",
		.stream_name = "Capture_2",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(capture_2),
	},
	{
		.name = "Capture_3",
		.stream_name = "Capture_3",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(capture_3),
	},
	{
		.name = "Capture_Mono_1",
		.stream_name = "Capture_Mono_1",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_capture = 1,
		SND_SOC_DAILINK_REG(capture_mono_1),
	},
	{
		.name = "Hostless_LPBK",
		.stream_name = "Hostless_LPBK",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(hostless_lpbk),
	},
	{
		.name = "Hostless_Speech",
		.stream_name = "Hostless_Speech",
		.trigger = {SND_SOC_DPCM_TRIGGER_PRE,
			    SND_SOC_DPCM_TRIGGER_PRE},
		.dynamic = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(hostless_speech),
	},
	/* BE */
	{
		.name = "Primary Codec",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(primary_codec),
	},
	{
		.name = "PCM 1",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(pcm1),
	},
	{
		.name = "PCM 2",
		.no_pcm = 1,
		.dpcm_playback = 1,
		.dpcm_capture = 1,
		.ignore_suspend = 1,
		SND_SOC_DAILINK_REG(pcm2),
	},
};

struct mt6797_mt6351_priv {
	struct gpio_desc *spk_amp;
	u32 spk_amp_mode;
	struct snd_soc_jack hp_jack;
};

/*
 * The retail nikel DT (which lives in p21 and cannot be replaced here) has a
 * stripped "sound" node without speaker-amp-gpios/speaker-amp-mode.  Fall
 * back to the stock wiring: AW8736 enable on GPIO71, three rising edges for
 * the 0.8 W mode.  Both can be overridden with module parameters.
 */
static int spk_amp_gpio = 71;
module_param(spk_amp_gpio, int, 0644);
MODULE_PARM_DESC(spk_amp_gpio,
		 "Speaker amp GPIO when DT lacks speaker-amp-gpios (-1 = none)");
static int spk_amp_mode = 3;
module_param(spk_amp_mode, int, 0644);
MODULE_PARM_DESC(spk_amp_mode,
		 "Speaker amp power mode (number of enable pulses) when DT lacks speaker-amp-mode");

static struct snd_soc_jack_pin mt6797_mt6351_hp_jack_pins[] = {
	{ .pin = "Headphone", .mask = SND_JACK_HEADPHONE },
};

/* Plug detection by a switch contact of the socket ("hp-det-gpios") */
static struct snd_soc_jack_gpio mt6797_mt6351_hp_jack_gpio = {
	.name = "hp-det",
	.report = SND_JACK_HEADPHONE,
	.debounce_time = 250,
};

/*
 * External loudspeaker amplifier behind the codec's line output. Amplifiers
 * of the AW8736 kind take their output power mode from the number of rising
 * edges on the enable pin ("speaker-amp-mode", one edge = mode 1 = a plain
 * high level); the pulses must be 0.75 to 10 us wide, so they are sent with
 * interrupts off.
 */
static int mt6797_mt6351_spk_event(struct snd_soc_dapm_widget *w,
				   struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_card *card = w->dapm->card;
	struct mt6797_mt6351_priv *priv = snd_soc_card_get_drvdata(card);
	unsigned long flags;
	unsigned int i;

	if (!priv->spk_amp)
		return 0;

	if (!SND_SOC_DAPM_EVENT_ON(event)) {
		gpiod_set_value_cansleep(priv->spk_amp, 0);
		usleep_range(1000, 2000);
		return 0;
	}

	if (priv->spk_amp_mode < 2 || gpiod_cansleep(priv->spk_amp)) {
		gpiod_set_value_cansleep(priv->spk_amp, 1);
	} else {
		gpiod_set_value(priv->spk_amp, 0);
		usleep_range(1000, 2000);
		local_irq_save(flags);
		for (i = 0; i < priv->spk_amp_mode; i++) {
			gpiod_set_value(priv->spk_amp, 0);
			udelay(2);
			gpiod_set_value(priv->spk_amp, 1);
			udelay(2);
		}
		local_irq_restore(flags);
	}
	msleep(25);

	return 0;
}

static const struct snd_soc_dapm_widget mt6797_mt6351_widgets[] = {
	SND_SOC_DAPM_SPK("Speaker", mt6797_mt6351_spk_event),
	SND_SOC_DAPM_HP("Headphone", NULL),
};

static int mt6797_mt6351_late_probe(struct snd_soc_card *card)
{
	struct mt6797_mt6351_priv *priv = snd_soc_card_get_drvdata(card);
	int ret;

	if (!device_property_present(card->dev, "hp-det-gpios"))
		return 0;

	ret = snd_soc_card_jack_new_pins(card, "Headphone Jack", SND_JACK_HEADPHONE,
					 &priv->hp_jack, mt6797_mt6351_hp_jack_pins,
					 ARRAY_SIZE(mt6797_mt6351_hp_jack_pins));
	if (ret)
		return ret;

	return snd_soc_jack_add_gpiods(card->dev, &priv->hp_jack, 1,
				       &mt6797_mt6351_hp_jack_gpio);
}

static const struct snd_soc_dapm_route mt6797_mt6351_routes[] = {
	{"Speaker", NULL, "LINEOUT L"},
	{"Headphone", NULL, "Headphone L"},
	{"Headphone", NULL, "Headphone R"},
};

static const struct snd_kcontrol_new mt6797_mt6351_controls[] = {
	SOC_DAPM_PIN_SWITCH("Speaker"),
};

static struct snd_soc_card mt6797_mt6351_card = {
	.name = "mt6797-mt6351",
	.owner = THIS_MODULE,
	.dai_link = mt6797_mt6351_dai_links,
	.num_links = ARRAY_SIZE(mt6797_mt6351_dai_links),
	.dapm_widgets = mt6797_mt6351_widgets,
	.num_dapm_widgets = ARRAY_SIZE(mt6797_mt6351_widgets),
	.dapm_routes = mt6797_mt6351_routes,
	.num_dapm_routes = ARRAY_SIZE(mt6797_mt6351_routes),
	.controls = mt6797_mt6351_controls,
	.num_controls = ARRAY_SIZE(mt6797_mt6351_controls),
	.late_probe = mt6797_mt6351_late_probe,
};

static int mt6797_mt6351_spk_gpio_match(struct gpio_chip *gc, void *data)
{
	return gc->label && strstr(gc->label, "pinctrl");
}

static int mt6797_mt6351_probe_spk_amp(struct platform_device *pdev,
				       struct mt6797_mt6351_priv *priv)
{
	struct device *dev = &pdev->dev;
	struct gpio_chip *gc;
	int gpio, ret;

	priv->spk_amp = devm_gpiod_get_optional(dev, "speaker-amp",
						GPIOD_OUT_LOW);
	if (IS_ERR(priv->spk_amp))
		return dev_err_probe(dev, PTR_ERR(priv->spk_amp),
				     "cannot get the speaker amplifier GPIO\n");

	/* Fallback for the stripped p21 DT: stock AW8736 on GPIO71. */
	if (!priv->spk_amp && spk_amp_gpio >= 0) {
		gc = gpiochip_find(NULL, mt6797_mt6351_spk_gpio_match);
		if (!gc) {
			dev_warn(dev, "no MT6797 pinctrl GPIO chip found\n");
			return 0;
		}
		if (spk_amp_gpio >= gc->ngpio) {
			dev_warn(dev, "speaker amp GPIO %d out of range (%u)\n",
				 spk_amp_gpio, gc->ngpio);
			return 0;
		}
		gpio = gc->base + spk_amp_gpio;
		ret = devm_gpio_request(dev, gpio, "spk-amp");
		if (ret) {
			dev_warn(dev, "speaker amp GPIO %d (global %d) unavailable: %d\n",
				 spk_amp_gpio, gpio, ret);
			return 0;
		}
		priv->spk_amp = gpio_to_desc(gpio);
		if (!priv->spk_amp) {
			dev_warn(dev, "speaker amp GPIO %d has no descriptor\n",
				 gpio);
			return 0;
		}
		/* This also muxes the pin to the GPIO function. */
		ret = gpiod_direction_output(priv->spk_amp, 0);
		if (ret) {
			dev_warn(dev, "speaker amp GPIO %d output failed: %d\n",
				 spk_amp_gpio, ret);
			priv->spk_amp = NULL;
			return 0;
		}
		dev_info(dev, "speaker amp fallback on GPIO%d (DT property missing)\n",
			 spk_amp_gpio);
	}

	return 0;
}

static int mt6797_mt6351_dev_probe(struct platform_device *pdev)
{
	struct snd_soc_card *card = &mt6797_mt6351_card;
	struct device_node *platform_node, *codec_node;
	struct snd_soc_dai_link *dai_link;
	struct mt6797_mt6351_priv *priv;
	int ret, i;

	card->dev = &pdev->dev;

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	ret = mt6797_mt6351_probe_spk_amp(pdev, priv);
	if (ret)
		return ret;

	priv->spk_amp_mode = 1;
	if (!device_property_read_u32(&pdev->dev, "speaker-amp-mode",
				      &priv->spk_amp_mode)) {
		/* DT value wins */
	} else {
		priv->spk_amp_mode = spk_amp_mode;
	}
	if (priv->spk_amp_mode < 1 || priv->spk_amp_mode > 8) {
		dev_err(&pdev->dev, "speaker-amp-mode %u out of range\n",
			priv->spk_amp_mode);
		return -EINVAL;
	}
	snd_soc_card_set_drvdata(card, priv);

	platform_node = of_parse_phandle(pdev->dev.of_node,
					 "mediatek,platform", 0);
	if (!platform_node) {
		dev_err(&pdev->dev, "Property 'platform' missing or invalid\n");
		return -EINVAL;
	}
	for_each_card_prelinks(card, i, dai_link) {
		if (dai_link->platforms->name)
			continue;
		dai_link->platforms->of_node = platform_node;
	}

	codec_node = of_parse_phandle(pdev->dev.of_node,
				      "mediatek,audio-codec", 0);
	if (!codec_node) {
		dev_err(&pdev->dev,
			"Property 'audio-codec' missing or invalid\n");
		ret = -EINVAL;
		goto put_platform_node;
	}
	for_each_card_prelinks(card, i, dai_link) {
		if (dai_link->codecs->name)
			continue;
		dai_link->codecs->of_node = codec_node;
	}

	ret = devm_snd_soc_register_card(&pdev->dev, card);
	if (ret)
		dev_err(&pdev->dev, "%s snd_soc_register_card fail %d\n",
			__func__, ret);

	of_node_put(codec_node);
put_platform_node:
	of_node_put(platform_node);
	return ret;
}

#ifdef CONFIG_OF
static const struct of_device_id mt6797_mt6351_dt_match[] = {
	{.compatible = "mediatek,mt6797-mt6351-sound",},
	{}
};
MODULE_DEVICE_TABLE(of, mt6797_mt6351_dt_match);
#endif

static struct platform_driver mt6797_mt6351_driver = {
	.driver = {
		.name = "mt6797-mt6351",
#ifdef CONFIG_OF
		.of_match_table = mt6797_mt6351_dt_match,
#endif
	},
	.probe = mt6797_mt6351_dev_probe,
};

module_platform_driver(mt6797_mt6351_driver);

/* Module information */
MODULE_DESCRIPTION("MT6797 MT6351 ALSA SoC machine driver");
MODULE_AUTHOR("KaiChieh Chuang <kaichieh.chuang@mediatek.com>");
MODULE_LICENSE("GPL v2");
MODULE_ALIAS("mt6797 mt6351 soc card");

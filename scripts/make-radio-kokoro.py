# Radio voices made with Kokoro (https://github.com/thewh1teagle/kokoro-onnx):
# the same characters and lines as the Piper set in static/general/radio, said
# by Kokoro voices and put through a field-radio effect.
#
#   pip install kokoro-onnx soundfile scipy numpy
#   (models: kokoro-v1.0.onnx and voices-v1.0.bin from the kokoro-onnx releases)
#   python scripts/make-radio-kokoro.py <models dir> static/general/radio_kokoro
#
# Writes <out>/<voice>/{sel,ack,bsy}_NN_name.wav, mono 16-bit 22050 Hz.

import os
import sys

import numpy as np
import soundfile as sf
from kokoro_onnx import Kokoro
from scipy.signal import butter, resample_poly, sosfilt

RATE = 22050

# Voice, Kokoro speaker, speed (1 is normal; they talk a little quick).
VOICES = [
	("sergeant", "am_onyx",    1.05),
	("trooper",  "am_michael", 1.10),
	("officer",  "bm_george",  1.05),
	("veteran",  "am_fenrir",  1.00),
	("rookie",   "am_puck",    1.15),
	("captain",  "bm_lewis",   1.05),
	("grunt",    "am_eric",    1.10),
]

SELECT = [
	("sel_01_reporting",        "Reporting!"),
	("sel_02_awaiting_orders",  "Awaiting orders."),
	("sel_03_ready",            "Ready!"),
	("sel_04_standing_by",      "Standing by."),
	("sel_05_your_orders",      "Your orders?"),
	("sel_06_at_your_command",  "At your command!"),
	("sel_07_go_ahead",         "Go ahead."),
	("sel_08_orders_sir",       "Orders, sir?"),
	("sel_09_ready_for_action", "Ready for action!"),
	("sel_10_sir",              "Sir!"),
]

ACKNOWLEDGE = [
	("ack_01_acknowledged", "Acknowledged."),
	("ack_02_affirmative",  "Affirmative!"),
	("ack_03_yes_sir",      "Yes, sir!"),
	("ack_04_moving_out",   "Moving out!"),
	("ack_05_on_my_way",    "On my way."),
	("ack_06_roger_that",   "Roger that."),
	("ack_07_understood",   "Understood."),
	("ack_08_right_away",   "Right away, sir!"),
	("ack_09_copy_that",    "Copy that."),
	("ack_10_will_do",      "Will do."),
]

# Every voice has the first two busy lines; the other three come from the
# pool, different for each, as in make-radio-busy.ps1.
BUSY_COMMON = [
	("bsy_01_under_attack",  "We're under attack!"),
	("bsy_02_bit_busy_here", "A bit busy here!"),
]
BUSY_POOL = [
	("taking_fire",     "Taking fire!"),
	("engaging",        "Contact! Engaging!"),
	("not_now",         "Not now, we're under fire!"),
	("little_busy_sir", "Little busy, sir!"),
	("heavy_fire",      "Taking heavy fire!"),
	("can_it_wait",     "Can it wait? We're fighting!"),
	("hostiles_on_us",  "Hostiles on us!"),
	("in_the_thick",    "We're in the thick of it!"),
]


def trim(a, sr, threshold=0.01, pad=0.03):
	loud = np.flatnonzero(np.abs(a) > threshold * np.abs(a).max())
	if len(loud) == 0:
		return a
	p = int(pad * sr)
	return a[max(0, loud[0] - p):loud[-1] + p]


def band(noise, lo, hi):
	return sosfilt(butter(2, [lo, hi], btype="band", fs=RATE, output="sos"), noise)


def squelch(rnd, seconds, level):
	"""A burst of static that fades out: the click of the key."""
	n = int(seconds * RATE)
	env = np.linspace(1.0, 0.0, n) ** 2
	return band(rnd.standard_normal(n), 800, 3500) * env * level


def radio(voice, rnd, hiss, crackle):
	"""Field radio: narrow band, driven hard, hiss, crackle and squelch."""
	x = voice / np.abs(voice).max()

	# Overdriven mic and amplifier, then the narrow band of a radio.
	x = np.tanh(x * 3.0) / np.tanh(3.0)
	x = sosfilt(butter(4, [320, 3000], btype="band", fs=RATE, output="sos"), x)
	x = x / np.abs(x).max()

	# A slight wobble in the signal strength.
	t = np.arange(len(x)) / RATE
	x *= 1.0 - 0.08 * (0.5 + 0.5 * np.sin(2 * np.pi * rnd.uniform(3, 7) * t + rnd.uniform(0, 6)))

	lead = np.zeros(int(0.03 * RATE))
	head = squelch(rnd, 0.07, 0.35)
	tail = squelch(rnd, 0.16, 0.45)
	y = np.concatenate([lead, head, x, tail])

	y += band(rnd.standard_normal(len(y)), 400, 5000) * hiss * 0.5
	hits = rnd.random(len(y)) < crackle
	y[hits] += rnd.uniform(-0.6, 0.6, hits.sum())

	# Fade the ends so there is no click on the mixer.
	fade = int(0.005 * RATE)
	y[:fade] *= np.linspace(0, 1, fade)
	y[-fade:] *= np.linspace(1, 0, fade)
	return 0.88 * y / np.abs(y).max()


def main():
	models, out = sys.argv[1], sys.argv[2]
	kokoro = Kokoro(os.path.join(models, "kokoro-v1.0.onnx"), os.path.join(models, "voices-v1.0.bin"))
	rnd = np.random.default_rng(777)
	total = 0

	for i, (name, speaker, speed) in enumerate(VOICES):
		busy = list(BUSY_COMMON)
		for k in range(3):
			key, text = BUSY_POOL[(i * 3 + k) % len(BUSY_POOL)]
			busy.append(("bsy_%02d_%s" % (k + 3, key), text))

		lines = [(f, t, speed, False) for f, t in SELECT + ACKNOWLEDGE]
		lines += [(f, t, speed * 1.08, True) for f, t in busy]  # In a hurry.

		os.makedirs(os.path.join(out, name), exist_ok=True)
		for fn, text, s, fight in lines:
			audio, sr = kokoro.create(text, voice=speaker, speed=s, lang="en-us" if speaker[0] == "a" else "en-gb")
			audio = trim(np.asarray(audio, dtype=np.float64), sr)
			audio = resample_poly(audio, RATE, sr)

			hiss = rnd.uniform(0.06, 0.10) + (0.05 if fight else 0.0)  # More static in a fight.
			crackle = rnd.uniform(0.0004, 0.0008) * (1.5 if fight else 1.0)
			y = radio(audio, rnd, hiss, crackle)

			sf.write(os.path.join(out, name, fn + ".wav"), y, RATE, subtype="PCM_16")
			total += 1
			print("%-9s %-26s %s" % (name, fn, text))

	print("Wrote %d files to %s" % (total, out))


if __name__ == "__main__":
	main()

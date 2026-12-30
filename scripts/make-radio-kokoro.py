# Radio voices made with Kokoro (https://github.com/thewh1teagle/kokoro-onnx):
# the same characters and lines as the Piper set in static/general/radio, said
# by Kokoro voices and put through a field radio, whose static and clicks are
# recordings (scripts/radio-static).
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

# Every voice has the first busy line; the other three come from the
# pool, different for each, as in make-radio-busy.ps1.
BUSY_COMMON = [
	("bsy_01_under_attack",  "We're under attack!"),
]
BUSY_POOL = [
	("taking_fire",     "Taking fire!"),
	("engaging",        "Contact! Engaging!"),
	("heavy_fire",      "Taking heavy fire!"),
	("hostiles_on_us",  "Hostiles on us!"),
	("in_the_thick",    "We're in the thick of it!"),
]


def trim(a, sr, threshold=0.01, pad=0.03):
	loud = np.flatnonzero(np.abs(a) > threshold * np.abs(a).max())
	if len(loud) == 0:
		return a
	p = int(pad * sr)
	return a[max(0, loud[0] - p):loud[-1] + p]


# Recordings of radio static, made with Stable Audio 3 Medium and used as they
# are: static_A to F, and end_A to F, the click or squelch each cuts off with.
STATIC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "radio-static")


def recording(name):
	return sf.read(os.path.join(STATIC, name + ".wav"))[0]


def lengthen(x, n):
	"""Static of n samples: from the start, and over again if it is too short."""
	fade = int(0.08 * RATE)
	t = np.linspace(0, np.pi / 2, fade)
	loop = x[int(0.15 * RATE):]     # Without the way it starts.
	y = x
	while len(y) < n:
		y = np.concatenate([y[:-fade], y[-fade:] * np.cos(t) + loop[:fade] * np.sin(t), loop[fade:]])
	return y[:n]


def radio(voice, rnd, fight, clean=False):
	"""Field radio: a narrow, overdriven band over one of the recordings of static,
	at random, which ends with its click or squelch.  clean is speech that has been
	through a radio before."""
	x = voice / np.abs(voice).max()

	if not clean:
		x = np.tanh(x * 2.4) / np.tanh(2.4)
		x = sosfilt(butter(4, [320, 3200], btype="band", fs=RATE, output="sos"), x)
		x = x / np.abs(x).max()

	level = np.sqrt((x ** 2).mean())
	which = "ABCDEF"[rnd.integers(0, 6)]
	start = int(0.14 * RATE)
	static = lengthen(recording("static_" + which), start + len(x) + int(0.03 * RATE))
	end = recording("end_" + which)

	# Under the voice, a little more of it in a fight; the end nearly as loud as the voice.
	static = static * min(level * (0.16 if fight else 0.11) / np.sqrt((static ** 2).mean()), 6.0)
	n = int(0.05 * RATE)
	end = end * level * 0.60 / np.sqrt(np.convolve(end ** 2, np.ones(n) / n, "same").max())

	y = np.concatenate([static, end])
	y[start:start + len(x)] += x

	fade = int(0.004 * RATE)
	y[:fade] *= np.linspace(0, 1, fade)
	y[-fade:] *= np.linspace(1, 0, fade)

	# The voices as loud as each other, peaks rounded off rather than the whole turned down.
	y *= 0.15 / level
	return 0.88 * np.tanh(y / 0.88)


def main():
	models, out = sys.argv[1], sys.argv[2]
	kokoro = Kokoro(os.path.join(models, "kokoro-v1.0.onnx"), os.path.join(models, "voices-v1.0.bin"))
	rnd = np.random.default_rng(777)
	total = 0

	for i, (name, speaker, speed) in enumerate(VOICES):
		busy = list(BUSY_COMMON)
		for k in range(3):
			key, text = BUSY_POOL[(i * 3 + k) % len(BUSY_POOL)]
			busy.append(("bsy_%02d_%s" % (k + 2, key), text))

		lines = [(f, t, speed, False) for f, t in SELECT + ACKNOWLEDGE]
		lines += [(f, t, speed * 1.08, True) for f, t in busy]  # In a hurry.

		os.makedirs(os.path.join(out, name), exist_ok=True)
		for fn, text, s, fight in lines:
			audio, sr = kokoro.create(text, voice=speaker, speed=s, lang="en-us" if speaker[0] == "a" else "en-gb")
			audio = trim(np.asarray(audio, dtype=np.float64), sr)
			audio = resample_poly(audio, RATE, sr)

			y = radio(audio, rnd, fight)

			sf.write(os.path.join(out, name, fn + ".wav"), y, RATE, subtype="PCM_16")
			total += 1
			print("%-9s %-26s %s" % (name, fn, text))

	print("Wrote %d files to %s" % (total, out))


if __name__ == "__main__":
	main()

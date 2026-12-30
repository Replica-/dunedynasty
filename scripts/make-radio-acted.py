# Radio voices that act, made with Qwen3-TTS 1.7B: calm on the radio, shouting
# when under fire.
#
#   pip install qwen-tts librosa soundfile scipy transformers    (NVIDIA card, 8 GB)
#   python scripts/make-radio-acted.py record <models dir> <takes dir>
#   python scripts/make-radio-acted.py mix <takes dir> static/general/radio_acted
#
# <models dir> holds Qwen3-TTS-12Hz-1.7B-VoiceDesign as voicedesign, -Base as base
# and openai/whisper-base.en as whisper-base.en.
#
# Each character is designed from a description, once calm and once shouting.
# The lines copy the delivery of the one or the other, with the voice of the calm
# one, so it is the same person.  Of several tries the one with the right words
# is kept, and of shouts the one that sounds most like shouting.
# mix puts them through the field radio of make-radio-kokoro.py.

import glob
import os
import re
import sys

import numpy as np
import soundfile as sf

CAST = {
	"sergeant": "A gruff army sergeant in his forties, deep gravelly voice, American accent.",
	"trooper":  "A young infantry soldier in his twenties, clear firm medium-pitched male voice, American accent.",
	"officer":  "A tank officer in his thirties, crisp firm baritone voice, British accent.",
	"veteran":  "A weathered old soldier in his fifties, low hoarse smoky voice, American accent.",
	"rookie":   "A nervous eager recruit of nineteen, light youthful male voice, American accent.",
	"captain":  "A confident tank captain in his forties, strong resonant voice, British accent.",
	"grunt":    "A tough frontline soldier in his thirties, rough streetwise male voice, New York accent.",
	"gunner":   "A burly tank gunner in his thirties, loud thick bass voice, Scottish accent.",
	"scout":    "A quick sharp scout driver in his twenties, tense wiry tenor voice, Australian accent.",
	"pilot":    "A female combat vehicle driver in her thirties, strong clear alto voice, American accent.",
}

CALM = ("Speaking in a low, relaxed but alert voice over a military radio, confident, with natural expressive intonation and character, brisk pace, not raising the voice.",
	"Command, this is unit seven. We are in position and ready to move. Waiting for your orders, over.")
SHOUT = ("Shouting at the top of the lungs into a radio in the middle of a battle, panicked, strained and out of breath, desperate urgency.",
	"We're under attack! They're everywhere! Return fire, return fire! We need help out here, right now!")

SELECT = [
	("sel_01_reporting", "Reporting!"), ("sel_02_awaiting_orders", "Awaiting orders."),
	("sel_03_ready", "Ready!"), ("sel_04_standing_by", "Standing by."),
	("sel_05_your_orders", "Your orders?"), ("sel_06_at_your_command", "At your command!"),
	("sel_07_go_ahead", "Go ahead, command."), ("sel_08_orders_sir", "Orders, sir?"),
	("sel_10_listening", "We're listening."),
]
ACKNOWLEDGE = [
	("ack_01_acknowledged", "Acknowledged."), ("ack_02_affirmative", "Affirmative!"),
	("ack_03_yes_sir", "Yes, sir!"), ("ack_04_moving_out", "Moving out!"),
	("ack_05_on_my_way", "On my way."), ("ack_06_roger_that", "Roger that."),
	("ack_07_understood", "Understood."), ("ack_08_right_away", "Right away, sir!"),
	("ack_09_copy_that", "Copy that."), ("ack_10_consider_it_done", "Consider it done."),
]
# Selected in a fight.
BUSY = [
	("bsy_01_under_attack", "We're under attack!"), ("bsy_02_taking_fire", "Taking fire! Taking fire!"),
	("bsy_03_heavy_fire", "We're taking heavy fire!"), ("bsy_04_enemy_contact", "Enemy contact! Enemy contact!"),
	("bsy_05_been_hit", "We've been hit! Still fighting!"), ("bsy_06_your_orders", "Under fire! What are your orders?"),
	("bsy_07_holding", "We're holding them off!"), ("bsy_08_firefight", "We're in a firefight here!"),
]
# Given an order in a fight.  They always take it.
ORDER = [
	("hot_01_on_it", "Yes, sir! We're on it!"), ("hot_02_copy_going", "Copy that! Going now!"),
	("hot_03_roger", "Roger! Go, go, go!"), ("hot_04_right_away", "Right away, sir!"),
	("hot_05_understood", "Understood! Let's go!"), ("hot_06_affirmative", "Affirmative! Here we go!"),
	("hot_07_got_it", "Got it! Move, move!"), ("hot_08_will_do", "Yes, sir! Right now!"),
]
# Selected when outnumbered.
OVERWHELMED = [
	("ovr_01_everywhere", "They're everywhere!"), ("ovr_02_too_many", "There's too many of them!"),
	("ovr_03_overrun", "We're being overrun!"), ("ovr_04_backup", "We need backup, now!"),
	("ovr_05_pinned_down", "We're pinned down! Send help!"),
]

FIGHT = ("bsy", "hot", "ovr")
DESIGNS = 6
TRIES = 6
FRAMES = 12.5     # Of the model, per second.


def sound(wav, sr):
	"""Pitch in Hz, how bright it is in dB, and how lively in semitones.  A pushed voice is higher and brighter."""
	import librosa
	x = librosa.resample(np.asarray(wav, np.float32), orig_sr=sr, target_sr=12000)
	f0, voiced, _ = librosa.pyin(x, fmin=60, fmax=600, sr=12000, frame_length=1024, hop_length=256)
	rms = librosa.feature.rms(y=x, frame_length=1024, hop_length=256)[0][:len(voiced)]
	loud = rms > 0.15 * rms.max()
	spec = np.abs(librosa.stft(x, n_fft=1024, hop_length=256))[:, :len(voiced)][:, loud] ** 2
	hz = librosa.fft_frequencies(sr=12000, n_fft=1024)
	bright = 10 * np.log10(spec[(hz > 1000) & (hz < 5000)].sum() / max(spec[(hz > 80) & (hz <= 1000)].sum(), 1e-9) + 1e-9)
	pick = voiced & loud
	if pick.sum() <= 3:
		return 0.0, float(bright), 0.0
	return float(np.median(f0[pick])), float(bright), float(12 * np.std(np.log2(f0[pick])))


def cut(wav, sr):
	"""Silence off both ends."""
	e = np.sqrt(np.convolve(np.asarray(wav, np.float64) ** 2, np.ones(240) / 240, "same"))
	loud = np.flatnonzero(e > 0.03 * e.max())
	return np.asarray(wav)[max(0, loud[0] - int(0.03 * sr)):loud[-1] + int(0.06 * sr)]


def letters(text):
	return re.sub(r"[^a-z]", "", text.lower())


def record(models, takes):
	import gc
	from concurrent.futures import ThreadPoolExecutor
	from dataclasses import replace
	from difflib import SequenceMatcher

	import librosa
	import torch
	from qwen_tts import Qwen3TTSModel
	from transformers import WhisperForConditionalGeneration, WhisperProcessor

	os.makedirs(takes, exist_ok=True)
	torch.cuda.set_per_process_memory_fraction(0.68)     # Never into the computer's own memory, which is very slow.
	pool = ThreadPoolExecutor(6)

	def load(n):
		"""Speaking many lines at once is cheap, but turning them all into sound at once doesn't fit on the card."""
		model = Qwen3TTSModel.from_pretrained(os.path.join(models, n), device_map="cuda:0", dtype=torch.bfloat16, attn_implementation="sdpa")
		whole = model.model.speech_tokenizer.decode

		def decode(items, *args, **kwargs):
			wavs = []
			for i in range(0, len(items), 4):
				torch.cuda.empty_cache()
				got, sr = whole(items[i:i + 4], *args, **kwargs)
				wavs += list(got)
			return wavs, sr

		model.model.speech_tokenizer.decode = decode
		return model

	# The cast.
	todo = [n for n in CAST if not os.path.exists(os.path.join(takes, n + "_shout.wav"))]
	if todo:
		model = load("voicedesign")
		for name in todo:
			torch.manual_seed(11)
			kinds = [CALM] * DESIGNS + [SHOUT] * DESIGNS
			wavs = []
			for part in (kinds[:DESIGNS], kinds[DESIGNS:]):
				got, sr = model.generate_voice_design(text=[k[1] for k in part], language=["English"] * len(part),
					instruct=[CAST[name] + " " + k[0] for k in part], max_new_tokens=int(11 * FRAMES))
				wavs += [cut(w, sr) for w in got]
				torch.cuda.empty_cache()
			s = list(pool.map(lambda w: sound(w, sr), wavs))
			mid = np.percentile([x[0] for x in s[:DESIGNS]], 15)
			calm = min(range(DESIGNS), key=lambda i: abs(s[i][0] - mid))
			goal = mid * (1.9 if mid < 150 else 1.6)
			shout = min(range(DESIGNS, 2 * DESIGNS), key=lambda i: abs(np.log2(max(s[i][0], 40) / goal)) - 0.03 * s[i][1])
			sf.write(os.path.join(takes, name + "_calm.wav"), wavs[calm], sr)
			sf.write(os.path.join(takes, name + "_shout.wav"), wavs[shout], sr)
			print("%-9s calm %.0f Hz, shouts %s -> %.0f Hz" % (name, s[calm][0], [round(x[0]) for x in s[DESIGNS:]], s[shout][0]), flush=True)
		del model
		gc.collect()
		torch.cuda.empty_cache()

	# The lines.
	model = load("base")
	w = os.path.join(models, "whisper-base.en")
	ears = WhisperProcessor.from_pretrained(w)
	brain = WhisperForConditionalGeneration.from_pretrained(w, dtype=torch.float16).to("cuda:0")

	def hear(wavs, sr):
		feats = ears([librosa.resample(np.asarray(x, np.float32), orig_sr=sr, target_sr=16000) for x in wavs], sampling_rate=16000, return_tensors="pt").input_features
		with torch.inference_mode():
			return ears.batch_decode(brain.generate(feats.to("cuda:0", torch.float16), max_new_tokens=40), skip_special_tokens=True)

	for name in CAST:
		read = lambda kind, text: model.create_voice_clone_prompt(ref_audio=os.path.join(takes, "%s_%s.wav" % (name, kind)), ref_text=text)[0]
		calm = read("calm", CALM[1])
		shout = replace(read("shout", SHOUT[1]), ref_spk_embedding=calm.ref_spk_embedding)
		base = sound(*sf.read(os.path.join(takes, name + "_calm.wav")))
		pushed = sound(*sf.read(os.path.join(takes, name + "_shout.wav")))
		os.makedirs(os.path.join(takes, name), exist_ok=True)
		lines = [x for x in SELECT + ACKNOWLEDGE + BUSY + ORDER + OVERWHELMED if not os.path.exists(os.path.join(takes, name, x[0] + ".wav"))]

		for at in range(0, len(lines), 2):
			part = lines[at:at + 2]
			text = [t for _, t in part for _ in range(TRIES)]
			torch.manual_seed(100 + at)
			wavs, sr = model.generate_voice_clone(text=text, language=["English"] * len(text),
				voice_clone_prompt=[shout if f.startswith(FIGHT) else calm for f, _ in part for _ in range(TRIES)], max_new_tokens=int(5 * FRAMES))
			wavs = [cut(x, sr) for x in wavs]
			torch.cuda.empty_cache()
			found, heard = list(pool.map(lambda x: sound(x, sr), wavs)), hear(wavs, sr)

			for k, (f, t) in enumerate(part):
				fight = f.startswith(FIGHT)

				def score(i):
					words = SequenceMatcher(None, letters(t), letters(heard[i])).ratio()
					pace = len(letters(t)) / (len(wavs[i]) / sr)
					total = 3 * words - 0.15 * max(0, 7 - pace) - 0.1 * max(0, pace - 22)
					goal = max(pushed[0], 1.4 * base[0]) if fight else base[0] * 1.05
					total -= (1.2 if fight else 0.8) * abs(np.log2(max(found[i][0], 40) / goal))
					# Shouts by how pushed they are, the rest by how much life there is in them.
					return total + (0.05 * float(np.clip(found[i][1] - base[1], -4, 8)) if fight else 0.12 * min(found[i][2], 4.0))

				best = max(range(k * TRIES, (k + 1) * TRIES), key=score)
				sf.write(os.path.join(takes, name, f + ".wav"), wavs[best], sr)
				print("%-9s %-26s %4.0f Hz (calm %.0f) %+5.1f dB %.2fs  %s" % (name, f, found[best][0], base[0], found[best][1] - base[1], len(wavs[best]) / sr, heard[best].strip()), flush=True)


def mix(takes, out):
	import importlib.util
	from types import ModuleType

	from scipy.signal import resample_poly

	sys.modules.setdefault("kokoro_onnx", ModuleType("kokoro_onnx")).Kokoro = None
	path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "make-radio-kokoro.py")
	spec = importlib.util.spec_from_file_location("radio_kokoro", path)
	kokoro = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(kokoro)
	rnd = np.random.default_rng(779)
	total = 0

	for name in CAST:
		os.makedirs(os.path.join(out, name), exist_ok=True)
		for f in sorted(glob.glob(os.path.join(takes, name, "*.wav"))):
			x, sr = sf.read(f)
			g = np.gcd(sr, kokoro.RATE)
			x = resample_poly(x, kokoro.RATE // g, sr // g)
			fight = os.path.basename(f).startswith(FIGHT)
			sf.write(os.path.join(out, name, os.path.basename(f)), kokoro.radio(x, rnd, fight), kokoro.RATE, subtype="PCM_16")
			total += 1
	print("Wrote %d files to %s" % (total, out))


if __name__ == "__main__":
	{"record": record, "mix": mix}[sys.argv[1]](*sys.argv[2:4])

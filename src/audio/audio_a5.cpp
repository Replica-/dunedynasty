/* audio_a5.cpp */

#include <assert.h>
#include <allegro5/allegro.h>
#include <allegro5/allegro_audio.h>
#include <allegro5/allegro_memfile.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include "buildcfg.h"

#include "audio_a5.h"

#include "adl/sound_adlib.h"

#ifdef WITH_ACODEC
# include <allegro5/allegro_acodec.h>
#endif /* WITH_ACODEC */

#ifdef WITH_FLUIDSYNTH
# include "allegro_midi.h"
#else
# include "disable_midi.h"
#endif /* WITH_FLUIDSYNTH */

#ifdef WITH_AUD
# include "audlib/audlib_a5.h"
#else
# include "disable_aud.h"
#endif /* WITH_AUD */

extern "C" {
#include "errorlog.h"

#ifdef WITH_MAD
# include "allegro_mad.h"
#else
# include "disable_mad.h"
#endif /* WITH_MAD */

#include "audio.h"
#include "midi.h"
#include "mt32mpu.h"
#include "../common_a5.h"
#include "../file.h"
#include "../house.h"
#include "../table/sound.h"
#include "../timer/timer.h"
#include "../tools/random_xorshift.h"
}

/* Sample instance 0 for narrator voices.
 * Sample instance 1 for acknowledgements.
 * Other instances for general battle sounds.
 */
#define FIRST_EFFECT_INSTANCE 2
#define MAX_SAMPLE_INSTANCES 8      /* The narrator, the units' voices, and 6 sound effects at once. */
#define MAX_SAME_SAMPLE 2           /* Of those effects, as many the same. */

enum MusicStreamType {
	MUSICSTREAM_NONE,
	MUSICSTREAM_ADLIB,
	MUSICSTREAM_MIDI,
	MUSICSTREAM_FLUIDSYNTH,
	MUSICSTREAM_FLAC,
	MUSICSTREAM_MP3,
	MUSICSTREAM_OGG,
	MUSICSTREAM_AUD,
};

/* Music configuration. */
static const int SRATE = 44100;
static const int NUMFRAGS = 4;
static const int FRAGLEN = 2048;

static enum MusicStreamType curr_music_stream_type;
static ALLEGRO_AUDIO_STREAM *s_music_stream;
static ALLEGRO_AUDIO_STREAM *s_effect_stream;
static SoundAdLibPC *s_adlib;
static ALLEGRO_THREAD *s_music_thread;
static MIDI_PLAYER *s_fluid_player;
static MP3 *s_mp3;
static AUDSTREAM *s_aud;

static ALLEGRO_SAMPLE *s_sample[SAMPLEID_MAX];
static ALLEGRO_SAMPLE_INSTANCE *s_instance[MAX_SAMPLE_INSTANCES];
static ALLEGRO_VOICE *al_voice;
static ALLEGRO_MIXER *al_mixer;

static char *AudioA5_LoadInternalMusic(const MusicInfo *mid, uint32 *ret_length);
static void AudioA5_InitAdlibEffects(void);
static void AudioA5_FreeMusicStream(void);
static void AudioA5_UnloadRadioVoices(void);
static void AudioA5_UnloadWind(void);
static void AudioA5_FreeThump(void);

/*--------------------------------------------------------------*/
/* --record-audio: the game's own sound, as it is mixed, to a WAV file.  Only the
 * game is in it, not the rest of the computer.  Next to it, <file>.start has the
 * time the first sample was mixed (milliseconds since 1970), so that it can be
 * lined up with a video of the window.
 */

const char *g_recordAudioPath = NULL;

static FILE *s_record;
static uint32_t s_recordFrames;
static uint32_t s_recordSinceHeader;

static void
AudioA5_WriteWavHeader(FILE *f, uint32_t frames)
{
	const uint32_t dataBytes = frames * 4;
	unsigned char h[44];
	const uint32_t riff = 36 + dataBytes, fmtLen = 16, rate = SRATE, byteRate = SRATE * 4;
	const uint16_t pcm = 1, channels = 2, align = 4, bits = 16;

	memcpy(h + 0, "RIFF", 4);  memcpy(h + 4, &riff, 4);
	memcpy(h + 8, "WAVE", 4);  memcpy(h + 12, "fmt ", 4);
	memcpy(h + 16, &fmtLen, 4); memcpy(h + 20, &pcm, 2);
	memcpy(h + 22, &channels, 2); memcpy(h + 24, &rate, 4);
	memcpy(h + 28, &byteRate, 4); memcpy(h + 32, &align, 2);
	memcpy(h + 34, &bits, 2);  memcpy(h + 36, "data", 4);
	memcpy(h + 40, &dataBytes, 4);

	fseek(f, 0, SEEK_SET);
	fwrite(h, 1, sizeof(h), f);
	fseek(f, 0, SEEK_END);
}

static void
AudioA5_RecordCallback(void *buf, unsigned int samples, void *data)
{
	(void)data;

	if (s_record == NULL)
		return;

	if (s_recordFrames == 0) {
		char path[1024];
		struct timespec ts;

		timespec_get(&ts, TIME_UTC);
		snprintf(path, sizeof(path), "%s.start", g_recordAudioPath);

		FILE *f = fopen(path, "w");

		if (f != NULL) {
			fprintf(f, "%lld\n", (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
			fclose(f);
		}
	}

	const float *in = (const float *)buf;
	int16_t out[2 * 512];

	for (unsigned int done = 0; done < samples; ) {
		const unsigned int n = (samples - done > 512) ? 512 : samples - done;

		for (unsigned int i = 0; i < 2 * n; i++) {
			float v = in[2 * done + i] * 32767.0f;

			out[i] = (int16_t)((v > 32767.0f) ? 32767 : (v < -32768.0f) ? -32768 : v);
		}

		fwrite(out, sizeof(out[0]), 2 * n, s_record);
		done += n;
	}

	s_recordFrames += samples;
	s_recordSinceHeader += samples;

	/* Keep the header right as it goes, so the file is good even if the game is killed. */
	if (s_recordSinceHeader >= (uint32_t)SRATE) {
		s_recordSinceHeader = 0;
		AudioA5_WriteWavHeader(s_record, s_recordFrames);
		fflush(s_record);
	}
}

static void
AudioA5_StopRecording(void)
{
	if (s_record == NULL)
		return;

	if (al_mixer != NULL)
		al_set_mixer_postprocess_callback(al_mixer, NULL, NULL);

	FILE *f = s_record;

	s_record = NULL;
	AudioA5_WriteWavHeader(f, s_recordFrames);
	fclose(f);
}

static void
AudioA5_StartRecording(void)
{
	if (g_recordAudioPath == NULL || al_mixer == NULL)
		return;

	s_record = fopen(g_recordAudioPath, "wb");
	if (s_record == NULL) {
		Warning("Cannot record the audio to %s.\n", g_recordAudioPath);
		return;
	}

	s_recordFrames = 0;
	s_recordSinceHeader = 0;
	AudioA5_WriteWavHeader(s_record, 0);
	al_set_mixer_postprocess_callback(al_mixer, AudioA5_RecordCallback, NULL);
	atexit(AudioA5_StopRecording);
}

/*--------------------------------------------------------------*/

typedef struct MPUThreadArg {
	const MusicInfo *mid;
	uint8 *data;
} MPUThreadArg;

static void *
MPU_ThreadProc(ALLEGRO_THREAD *thread, void *arg0)
{
	const uint32 size = MPU_GetDataSize();
	MPUThreadArg *arg = (MPUThreadArg *)arg0;
	uint8 musicBuffer_buffer[size];
	uint16 musicBuffer_index = MPU_SetData(arg->data, arg->mid->track, musicBuffer_buffer);
	MPU_Play(musicBuffer_index);
	MPU_SetVolume(musicBuffer_index, 100 * music_volume, 0);

	ALLEGRO_EVENT_QUEUE *queue = al_create_event_queue();
	ALLEGRO_TIMER *timer = al_create_timer(1.0 / 120.0);
	assert(queue != NULL && timer != NULL);

	al_register_event_source(queue, al_get_timer_event_source(timer));
	al_start_timer(timer);

	while (!al_get_thread_should_stop(thread)) {
		ALLEGRO_EVENT event;
		al_wait_for_event(queue, &event);

		MPU_Interrupt();

		if (MPU_IsPlaying(musicBuffer_index) != 1)
			break;
	}

	MPU_Uninit();
	delete[] arg->data;
	delete arg;

	al_destroy_event_queue(queue);
	al_destroy_timer(timer);

	al_set_thread_should_stop(thread);
	return NULL;
}

/*--------------------------------------------------------------*/

static void
AudioA5_DisableMusicSet(enum MusicSet music_set)
{
	for (int musicID = MUSIC_STOP; musicID < MUSICID_MAX; musicID++) {
		MusicList *l = &g_table_music[musicID];

		for (int s = 0; s < l->length; s++) {
			if (l->song[s].music_set == music_set)
				l->song[s].enable &=~MUSIC_FOUND;
		}
	}
}

void
AudioA5_Init(void)
{
	bool enable_midi = false;


	if (!al_install_audio()) {
		Warning("al_install_audio() failed.\n");
		goto audio_init_failed;
	} else {
		g_enable_audio = true;
	}

	al_voice = al_create_voice(SRATE, ALLEGRO_AUDIO_DEPTH_INT16, ALLEGRO_CHANNEL_CONF_2);
	if (al_voice == NULL) {
		Warning("al_create_voice() failed.\n");
		goto audio_init_failed;
	}

	al_mixer = al_create_mixer(SRATE, ALLEGRO_AUDIO_DEPTH_FLOAT32, ALLEGRO_CHANNEL_CONF_2);
	if (al_mixer == NULL) {
		Warning("al_create_mixer() failed.\n");
		goto audio_init_failed;
	}

	al_attach_mixer_to_voice(al_mixer, al_voice);
	AudioA5_StartRecording();

	/* Headless: the audio system runs like normal, so that the tests cover it, but
	 * the mixer is turned right down and nothing is heard.
	 */
	if (g_headless)
		al_set_mixer_gain(al_mixer, 0.0f);

	for (int i = 0; i < MAX_SAMPLE_INSTANCES; i++) {
		s_instance[i] = al_create_sample_instance(NULL);
		al_attach_sample_instance_to_mixer(s_instance[i], al_mixer);
	}

#ifdef WITH_ACODEC
	al_init_acodec_addon();
#endif

	AudioA5_LoadRadioVoices(g_dune_data_dir);
	AudioA5_LoadWind(g_dune_data_dir);

	/* Initialise MIDI player. */
	if (g_table_music_set[MUSICSET_DUNE2_MIDI].enable)
		enable_midi = midi_init();

	if (!enable_midi)
		AudioA5_DisableMusicSet(MUSICSET_DUNE2_MIDI);

	/* Initialise FluidSynth. */
	if (g_table_music_set[MUSICSET_FLUIDSYNTH].enable && (sound_font_path[0] != '\0')) {
		s_fluid_player = create_midi_player(sound_font_path);

#ifdef WITH_FLUIDSYNTH
		if (s_fluid_player == NULL)
			Warning("create_midi_player( %s ) failed.\n", sound_font_path);
#endif
	} else {
		s_fluid_player = NULL;
	}

	if (s_fluid_player == NULL) {
		AudioA5_DisableMusicSet(MUSICSET_FLUIDSYNTH);
	}

	AudioA5_InitAdlibEffects();
	return;

audio_init_failed:

	al_destroy_mixer(al_mixer);
	al_mixer = NULL;

	al_destroy_voice(al_voice);
	al_voice = NULL;

	g_enable_audio = false;
	g_enable_subtitles = true;
}

void
AudioA5_Uninit(void)
{
	AudioA5_StopRecording();
	AudioA5_FreeThump();

	for (int sampleID = 0; sampleID < SAMPLEID_MAX; sampleID++) {
		al_destroy_sample(s_sample[sampleID]);
		s_sample[sampleID] = NULL;
	}

	for (int i = 0; i < MAX_SAMPLE_INSTANCES; i++) {
		al_destroy_sample_instance(s_instance[i]);
		s_instance[i] = NULL;
	}

	AudioA5_UnloadWind();
	AudioA5_UnloadRadioVoices();
	AudioA5_FreeMusicStream();

	if (s_effect_stream != NULL) {
		al_destroy_audio_stream(s_effect_stream);
		s_effect_stream = NULL;

		delete s_adlib;
		s_adlib = NULL;
	}

	midi_uninit();

	if (s_fluid_player != NULL) {
		destroy_midi_player(s_fluid_player);
		s_fluid_player = NULL;
	}

	al_destroy_mixer(al_mixer);
	al_destroy_voice(al_voice);
	al_uninstall_audio();
}

/*--------------------------------------------------------------*/

static char *
AudioA5_LoadInternalMusic(const MusicInfo *mid, uint32 *ret_length)
{
	char* filename;
	filename = (char*)calloc(strlen(mid->filename)+1, sizeof(char));
	strcpy(filename,mid->filename);
	if (mid->music_set == MUSICSET_DUNE2_MIDI) {
		if (g_midi_format == MIDI_FORMAT_PCS) {
			filename[strlen(filename) - 3] = 'P';
			filename[strlen(filename) - 2] = 'C';
			filename[strlen(filename) - 1] = 'S';
		} else if (g_midi_format == MIDI_FORMAT_TAN) {
			filename[strlen(filename) - 3] = 'T';
			filename[strlen(filename) - 2] = 'A';
			filename[strlen(filename) - 1] = 'N';
		} else if (g_midi_format == MIDI_FORMAT_MT32) {
			filename[strlen(filename) - 3] = 'X';
			filename[strlen(filename) - 2] = 'M';
			filename[strlen(filename) - 1] = 'I';
		}
	}
	uint16 file_index = File_Open(filename, FILE_MODE_READ);

	if (file_index == FILE_INVALID) {
		return NULL;
	}

	uint32 length = File_GetSize(file_index);
	assert(length != 0);

	char *buf = new char[length];
	if (buf == NULL) {
		File_Close(file_index);
		return NULL;
	}

	File_Read(file_index, buf, length);
	File_Close(file_index);
	*ret_length = length;
	return buf;
}

/* Note: We can only have one instance of SoundAdLibPC. */
static ALLEGRO_AUDIO_STREAM *
AudioA5_InitAdlib(const MusicInfo *mid)
{
	ALLEGRO_AUDIO_STREAM *stream;

	stream = al_create_audio_stream(NUMFRAGS, FRAGLEN, SRATE, ALLEGRO_AUDIO_DEPTH_INT16, ALLEGRO_CHANNEL_CONF_1);
	if (stream == NULL)
		return NULL;

	uint32 length;
	char *buf = AudioA5_LoadInternalMusic(mid, &length);
	if (buf == NULL) {
		al_destroy_audio_stream(stream);
		return NULL;
	}

	ALLEGRO_FILE *f = al_open_memfile(buf, length, "r");
	delete s_adlib;
	s_adlib = new SoundAdLibPC(f, SRATE, g_opl_mame);
	s_adlib->init();
	al_fclose(f);
	delete[] buf;

	al_set_audio_stream_gain(stream, music_volume);
	al_set_audio_stream_pan(stream, ALLEGRO_AUDIO_PAN_NONE);
	al_attach_audio_stream_to_mixer(stream, al_mixer);
	al_register_event_source(g_a5_input_queue, al_get_audio_stream_event_source(stream));
	return stream;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"

static ALLEGRO_AUDIO_STREAM *
AudioA5_InitFlac(const char *filename)
{
	char fn[PATH_MAX];

	snprintf(fn, sizeof(fn), "%s/%s.flac", g_dune_data_dir, filename);
	return al_load_audio_stream(fn, NUMFRAGS, FRAGLEN);
}

static MP3 *
AudioA5_InitMp3(const char *filename)
{
	char fn[PATH_MAX];

	snprintf(fn, sizeof(fn), "%s/%s.mp3", g_dune_data_dir, filename);

	return load_mp3(fn);
}

static ALLEGRO_AUDIO_STREAM *
AudioA5_InitOgg(const char *filename)
{
	char fn[PATH_MAX];

	snprintf(fn, sizeof(fn), "%s/%s.ogg", g_dune_data_dir, filename);
	return al_load_audio_stream(fn, NUMFRAGS, FRAGLEN);
}

static AUDSTREAM *
AudioA5_InitAud(const char *filename)
{
	char fn[PATH_MAX];

	snprintf(fn, sizeof(fn), "%s/%s.AUD", g_dune_data_dir, filename);

	ALLEGRO_FILE *f = al_fopen(fn, "rb");
	if (f == NULL)
		return NULL;

	return load_aud_stream(f);
}

#pragma GCC diagnostic pop

static void
AudioA5_FreeMusicStream(void)
{
	switch (curr_music_stream_type) {
		case MUSICSTREAM_NONE:
			return;

		case MUSICSTREAM_ADLIB:
			if (s_adlib != NULL) {
				delete s_adlib;
				s_adlib = NULL;

				if (s_music_stream == s_effect_stream)
					s_effect_stream = NULL;
			}
			break;

		case MUSICSTREAM_MIDI:
			al_destroy_thread(s_music_thread);
			s_music_thread = NULL;
			break;

		case MUSICSTREAM_FLUIDSYNTH:
			stop_midi_player(s_fluid_player);

			/* Note: the MIDI player likes to keep its own audio
			 * stream, so don't destroy it, just detach it.
			 */
			if (s_music_stream != NULL) {
				al_detach_audio_stream(s_music_stream);
				s_music_stream = NULL;
			}
			break;

		case MUSICSTREAM_FLAC:
		case MUSICSTREAM_OGG:
			break;

		case MUSICSTREAM_MP3:
			if (s_mp3 != NULL) {
				al_unregister_event_source(g_a5_input_queue, al_get_audio_stream_event_source(s_music_stream));
				unload_mp3(s_mp3);
				s_mp3 = NULL;
				s_music_stream = NULL;
			}
			break;

		case MUSICSTREAM_AUD:
			if (s_aud != NULL) {
				al_unregister_event_source(g_a5_input_queue, al_get_audio_stream_event_source(s_music_stream));
				unload_aud_stream(s_aud);
				s_aud = NULL;
				s_music_stream = NULL;
			}
			break;
	}

	if (s_music_stream != NULL) {
		al_destroy_audio_stream(s_music_stream);
		s_music_stream = NULL;
	}
}

static void
AudioA5_InitAdlibMusic(const MusicInfo *mid)
{
	const int track = mid->track;

	AudioA5_FreeMusicStream();

	ALLEGRO_AUDIO_STREAM *stream = AudioA5_InitAdlib(mid);
	if (stream == NULL) {
		curr_music_stream_type = MUSICSTREAM_NONE;
		return;
	}

	if (s_effect_stream != NULL)
		al_destroy_audio_stream(s_effect_stream);

	s_adlib->playTrack(track);
	s_music_stream = stream;
	s_effect_stream = stream;
	curr_music_stream_type = MUSICSTREAM_ADLIB;
}

static void
AudioA5_InitAdlibEffects(void)
{
	if (s_effect_stream == NULL)
		s_effect_stream = AudioA5_InitAdlib(&g_table_music[MUSIC_IDLE1].song[0]);
}

static void
AudioA5_InitMidiMusic(const MusicInfo *mid)
{
	AudioA5_FreeMusicStream();
	AudioA5_InitAdlibEffects();

	MPU_Init();

	/* Load music into memory in the main thread, otherwise the files
	 * loaded array s_file might get corrupted.
	 */
	MPUThreadArg *arg = new MPUThreadArg;
	uint32 length;
	arg->mid = mid;
	arg->data = (uint8 *)AudioA5_LoadInternalMusic(mid, &length);
	assert(arg->data != NULL);

	s_music_thread = al_create_thread(MPU_ThreadProc, (void *)arg);
	if (s_music_thread == NULL) {
		curr_music_stream_type = MUSICSTREAM_NONE;
		delete[] arg->data;
		delete arg;
		return;
	}

	curr_music_stream_type = MUSICSTREAM_MIDI;
	al_start_thread(s_music_thread);
}

static void
AudioA5_InitFluidsynthMusic(const MusicInfo *mid)
{
	const int track = mid->track;

	if (s_fluid_player == NULL)
		return;

	uint32 length;
	char *buf = AudioA5_LoadInternalMusic(mid, &length);
	if (buf == NULL)
		return;

	AudioA5_FreeMusicStream();
	AudioA5_InitAdlibEffects();

	bool play = play_xmidi(s_fluid_player, buf, length, track);
	delete[] buf;

	if (!play)
		return;

	s_music_stream = get_midi_player_audio_stream(s_fluid_player);
	al_set_audio_stream_gain(s_music_stream, music_volume);
	al_set_audio_stream_pan(s_music_stream, ALLEGRO_AUDIO_PAN_NONE);
	al_attach_audio_stream_to_mixer(s_music_stream, al_mixer);
	curr_music_stream_type = MUSICSTREAM_FLUIDSYNTH;
}

void
AudioA5_InitInternalMusic(const MusicInfo *mid)
{
	if (mid->music_set == MUSICSET_DUNE2_ADLIB) {
		AudioA5_InitAdlibMusic(mid);
	} else if (mid->music_set == MUSICSET_DUNE2_MIDI) {
		AudioA5_InitMidiMusic(mid);
	} else {
		AudioA5_InitFluidsynthMusic(mid);
	}
}

void
AudioA5_InitExternalMusic(const MusicInfo *ext)
{
	enum MusicStreamType next_music_stream_type = MUSICSTREAM_NONE;
	ALLEGRO_AUDIO_STREAM *stream = NULL;
	MP3 *next_mp3 = NULL;
	AUDSTREAM *next_aud = NULL;

	{
		stream = AudioA5_InitFlac(ext->filename);
		next_music_stream_type = MUSICSTREAM_FLAC;
	}

	if (stream == NULL) {
		next_mp3 = AudioA5_InitMp3(ext->filename);
		if (next_mp3 != NULL) {
			stream = get_mp3_stream(next_mp3);
			al_register_event_source(g_a5_input_queue, al_get_audio_stream_event_source(stream));
			next_music_stream_type = MUSICSTREAM_MP3;
		}
	}

	if (stream == NULL) {
		stream = AudioA5_InitOgg(ext->filename);
		next_music_stream_type = MUSICSTREAM_OGG;
	}

	if (stream == NULL) {
		next_aud = AudioA5_InitAud(ext->filename);
		if (next_aud != NULL) {
			stream = get_aud_stream(next_aud);
			al_register_event_source(g_a5_input_queue, al_get_audio_stream_event_source(stream));
			next_music_stream_type = MUSICSTREAM_AUD;
		}
	}

	if (stream == NULL) {
		curr_music_stream_type = MUSICSTREAM_NONE;
		return;
	}

	AudioA5_FreeMusicStream();
	AudioA5_InitAdlibEffects();

	s_music_stream = stream;
	s_mp3 = next_mp3;
	s_aud = next_aud;
	al_set_audio_stream_gain(s_music_stream, music_volume * ext->volume);
	al_set_audio_stream_pan(s_music_stream, ALLEGRO_AUDIO_PAN_NONE);
	al_attach_audio_stream_to_mixer(s_music_stream, al_mixer);
	curr_music_stream_type = next_music_stream_type;
}

void
AudioA5_SetMusicVolume(float volume)
{
	if (s_music_stream != NULL)
		al_set_audio_stream_gain(s_music_stream, volume);

	if (curr_music_stream_type == MUSICSTREAM_MIDI) {
		for (int i = 0; i < 8; i++) {
			// ((uint16)(volume*100) * 90) / 256 seems to work fine for non max-volumes,
			// but is a bit too low for max volume (1.0f). So we set it to the actual
			// max volume instead in this case.
			MPU_SetVolume(i, volume == 1.0f ? MPU_MAX_VOLUME : ((uint16)(volume*100) * 90) / 256, 0);
		}
	}
}

void
AudioA5_StopMusic(void)
{
	/* The difference between this and AudioA5_FreeMusicStream is that
	 * we retain Adlib for sound effects.
	 */
	switch (curr_music_stream_type) {
		case MUSICSTREAM_NONE:
			return;

		case MUSICSTREAM_ADLIB:
			if (s_adlib != NULL)
				s_adlib->haltTrack();
			break;

		case MUSICSTREAM_MIDI:
		case MUSICSTREAM_FLUIDSYNTH:
		case MUSICSTREAM_FLAC:
		case MUSICSTREAM_MP3:
		case MUSICSTREAM_OGG:
		case MUSICSTREAM_AUD:
			AudioA5_FreeMusicStream();
			break;
	}
}

void
AudioA5_PollMusic(void)
{
	ALLEGRO_AUDIO_STREAM *stream = s_effect_stream;

	if (curr_music_stream_type == MUSICSTREAM_FLUIDSYNTH && s_fluid_player != NULL) {
		poll_midi_player_fragment(s_fluid_player);
	}

	if (curr_music_stream_type == MUSICSTREAM_MP3 && s_mp3 != NULL) {
		const int ret = poll_mp3(s_mp3);

		/* Finished. */
		if (ret == 2) {
			AudioA5_FreeMusicStream();
			curr_music_stream_type = MUSICSTREAM_NONE;
		}
	}

	if (curr_music_stream_type == MUSICSTREAM_AUD && s_aud != NULL) {
		const int ret = poll_aud_stream(s_aud);

		/* Finished. */
		if (ret == 2) {
			AudioA5_FreeMusicStream();
			curr_music_stream_type = MUSICSTREAM_NONE;
		}
	}

	if (s_adlib == NULL || stream == NULL)
		return;

	void *frag = al_get_audio_stream_fragment(stream);
	if (frag == NULL)
		return;

	s_adlib->callback(s_adlib, (SoundAdLibPC::Uint8 *)frag,
			FRAGLEN * al_get_audio_depth_size(ALLEGRO_AUDIO_DEPTH_INT16));

	al_set_audio_stream_fragment(stream, frag);
}

bool
AudioA5_MusicIsPlaying(void)
{
	if (s_music_stream == NULL && s_music_thread == NULL)
		return false;

	switch (curr_music_stream_type) {
		default:
		case MUSICSTREAM_NONE:
			return false;

		case MUSICSTREAM_ADLIB:
			return s_adlib->isPlaying();

		case MUSICSTREAM_MIDI:
			return (s_music_thread != NULL) && (!al_get_thread_should_stop(s_music_thread));

		case MUSICSTREAM_FLUIDSYNTH:
			return get_midi_playing(s_fluid_player);

		case MUSICSTREAM_FLAC:
		case MUSICSTREAM_MP3:
		case MUSICSTREAM_OGG:
		case MUSICSTREAM_AUD:
			return al_get_audio_stream_playing(s_music_stream);
	}
}

void
AudioA5_PlaySoundEffect(enum SoundID effectID)
{
	if (s_adlib != NULL)
		s_adlib->playSoundEffect(effectID);
}

void
AudioA5_StoreSample(enum SampleID sampleID, uint8 file_index, uint32 file_size)
{
	char header[0x1A];
	char ignore1;
	unsigned int size = 0;
	unsigned char rate;
	char ignore2;
	uint8 *data = (uint8 *)al_malloc(file_size - 32);

	File_Read(file_index, header, 0x1A); /* "Creative Voice File..." */
	File_Read(file_index, &ignore1, 1); /* block type */
	File_Read(file_index, &size, 3);
	File_Read(file_index, &rate, 1);
	File_Read(file_index, &ignore2, 1);
	File_Read(file_index, data, file_size - 32);

	unsigned int freq = 1000000 / (256 - rate);
	ALLEGRO_AUDIO_DEPTH depth = ALLEGRO_AUDIO_DEPTH_UINT8;
	ALLEGRO_CHANNEL_CONF chan_conf = ALLEGRO_CHANNEL_CONF_1;

	al_destroy_sample(s_sample[sampleID]);
	s_sample[sampleID] = al_create_sample(data, size - 2, freq, depth, chan_conf, true);
}

bool
AudioA5_PlaySample(enum SampleID sampleID, float volume, float pan)
{
	int idx_start, idx_end;
	float gain;

	if (s_sample[sampleID] == NULL)
		return true;

	if (SAMPLE_BLASTER <= sampleID && sampleID < SAMPLEID_MAX) {
		idx_start = 0;
		idx_end = 0;
		gain = cutscene_sound_volume * volume;
		pan = ALLEGRO_AUDIO_PAN_NONE;
	} else if ((SAMPLE_VOICE_FRAGMENT_ENEMY <= sampleID && sampleID <= SAMPLE_VOICE_FRAGMENT_YOUR_NEXT_CONQUEST) ||
	    (sampleID == SAMPLE_RADAR_STATIC)) {
		idx_start = 0;
		idx_end = 0;
		gain = sound_volume * volume;
		pan = ALLEGRO_AUDIO_PAN_NONE;
	} else if (SAMPLE_AFFIRMATIVE <= sampleID && sampleID <= SAMPLE_MOVING_OUT) {
		idx_start = 1;
		idx_end = 1;
		gain = sound_volume * volume;
	} else {
		idx_start = FIRST_EFFECT_INSTANCE;
		idx_end = MAX_SAMPLE_INSTANCES - 1;
		gain = sound_volume * volume;
	}

	return AudioA5_PlaySampleRaw(sampleID, gain, pan, idx_start, idx_end);
}

bool
AudioA5_PlaySampleRaw(enum SampleID sampleID, float volume, float pan, int idx_start, int idx_end)
{
	if (s_sample[sampleID] == NULL)
		return true;

	if (pan < -100.0f)
		pan = ALLEGRO_AUDIO_PAN_NONE;

	/* Also for the cutscenes, which ask for a fixed range. */
	if (idx_end > MAX_SAMPLE_INSTANCES - 1)
		idx_end = MAX_SAMPLE_INSTANCES - 1;

	/* A big fight is not one sound over and over: a few of the same at a time will do. */
	if (idx_end - idx_start + 1 > MAX_SAME_SAMPLE) {
		int same = 0;

		for (int i = idx_start; i <= idx_end; i++) {
			if (al_get_sample_instance_playing(s_instance[i]) && al_get_sample(s_instance[i]) == s_sample[sampleID])
				same++;
		}

		if (same >= MAX_SAME_SAMPLE)
			return false;
	}

	for (int i = idx_start; i <= idx_end; i++) {
		ALLEGRO_SAMPLE_INSTANCE *si = s_instance[i];

		if (al_get_sample_instance_playing(si))
			continue;

		if (!al_set_sample(si, s_sample[sampleID]))
			continue;

		al_set_sample_instance_gain(si, volume);
		al_set_sample_instance_pan(si, pan);
		al_play_sample_instance(si);
		return true;
	}

	/* All busy: a sound that is clearly louder, so nearer, takes the place of the quietest effect. */
	if (idx_start == FIRST_EFFECT_INSTANCE) {
		ALLEGRO_SAMPLE_INSTANCE *quietest = s_instance[idx_start];

		for (int i = idx_start + 1; i <= idx_end; i++) {
			if (al_get_sample_instance_gain(s_instance[i]) < al_get_sample_instance_gain(quietest))
				quietest = s_instance[i];
		}

		if (volume > 1.25f * al_get_sample_instance_gain(quietest)) {
			al_stop_sample_instance(quietest);

			if (al_set_sample(quietest, s_sample[sampleID])) {
				al_set_sample_instance_gain(quietest, volume);
				al_set_sample_instance_pan(quietest, pan);
				al_play_sample_instance(quietest);
				return true;
			}
		}
	}

	return false;
}

bool
AudioA5_PollNarrator(void)
{
	return (al_get_sample_instance_playing(s_instance[0]));
}

/*--------------------------------------------------------------*/

/* Radio voices: extra spoken lines for selecting and ordering units, loaded
 * from <data dir>/radio_acted/, radio/ (the Piper set) or radio_kokoro/,
 * as g_radio_voice_set says, then <voice name>/{sel,ack,bsy,hot,ovr}_*.wav.  Each voice
 * is a character, and each unit keeps the same one.
 */

#define RADIO_MAX_VOICES 16
#define RADIO_MAX_LINES 24

static ALLEGRO_SAMPLE *s_radio[RADIO_MAX_VOICES][RADIO_NUM_KINDS][RADIO_MAX_LINES];
static int s_radio_lines[RADIO_MAX_VOICES][RADIO_NUM_KINDS];
static int s_radio_last[RADIO_MAX_VOICES][RADIO_NUM_KINDS];
static int s_radio_voices = 0;

static void
AudioA5_LoadRadioVoice(const char *dir)
{
	if (s_radio_voices >= RADIO_MAX_VOICES)
		return;

	ALLEGRO_FS_ENTRY *d = al_create_fs_entry(dir);
	if (d == NULL || !al_open_directory(d)) {
		if (d != NULL)
			al_destroy_fs_entry(d);
		return;
	}

	const int voice = s_radio_voices;
	static const char *prefix[RADIO_NUM_KINDS] = { "sel_", "ack_", "bsy_", "hot_", "ovr_" };

	for (ALLEGRO_FS_ENTRY *e = al_read_directory(d); e != NULL; e = al_read_directory(d)) {
		const char *path = al_get_fs_entry_name(e);
		const char *name = strrchr(path, '/');
		const char *name2 = strrchr(path, '\\');
		if (name2 != NULL && (name == NULL || name2 > name)) name = name2;
		name = (name != NULL) ? name + 1 : path;

		for (int kind = 0; kind < RADIO_NUM_KINDS; kind++) {
			if (strncmp(name, prefix[kind], 4) != 0 || s_radio_lines[voice][kind] >= RADIO_MAX_LINES)
				continue;

			ALLEGRO_SAMPLE *s = al_load_sample(path);
			if (s != NULL)
				s_radio[voice][kind][s_radio_lines[voice][kind]++] = s;
		}

		al_destroy_fs_entry(e);
	}

	al_close_directory(d);
	al_destroy_fs_entry(d);

	if (s_radio_lines[voice][RADIO_SELECT] > 0 || s_radio_lines[voice][RADIO_ACKNOWLEDGE] > 0) {
		for (int kind = 0; kind < RADIO_NUM_KINDS; kind++)
			s_radio_last[voice][kind] = -1;
		s_radio_voices++;
	}
}

static void
AudioA5_LoadRadioVoiceSet(const char *dataDir, const char *folder)
{
	char root[1024];
	snprintf(root, sizeof(root), "%s%s", dataDir, folder);

	ALLEGRO_FS_ENTRY *d = al_create_fs_entry(root);
	if (d == NULL || !al_open_directory(d)) {
		if (d != NULL)
			al_destroy_fs_entry(d);
		return;
	}

	for (ALLEGRO_FS_ENTRY *e = al_read_directory(d); e != NULL; e = al_read_directory(d)) {
		if (al_get_fs_entry_mode(e) & ALLEGRO_FILEMODE_ISDIR)
			AudioA5_LoadRadioVoice(al_get_fs_entry_name(e));

		al_destroy_fs_entry(e);
	}

	al_close_directory(d);
	al_destroy_fs_entry(d);

	fprintf(stdout, "Radio voices: %d loaded after %s\n", s_radio_voices, root);
}

void
AudioA5_LoadRadioVoices(const char *dataDir)
{
	static const char *folder[RADIO_VOICES_NUM_SETS] = { "radio_acted", "radio", "radio_kokoro" };
	const int set = (0 <= g_radio_voice_set && g_radio_voice_set < RADIO_VOICES_NUM_SETS) ? g_radio_voice_set : RADIO_VOICES_ACTED;

	AudioA5_LoadRadioVoiceSet(dataDir, folder[set]);
}

int
AudioA5_RadioVoiceCount(void)
{
	return s_radio_voices;
}

bool
AudioA5_PlayRadio(int voiceSeed, enum RadioKind kind, float volume)
{
	if (s_radio_voices == 0 || al_mixer == NULL)
		return false;

	const int voice = (voiceSeed < 0 ? -voiceSeed : voiceSeed) % s_radio_voices;
	const int num = s_radio_lines[voice][kind];
	if (num == 0)
		return false;

	/* Any line but the one this voice said last. */
	int line = Random_Xorshift_Range(0, num - 1);
	if (num > 1 && line == s_radio_last[voice][kind])
		line = (line + 1) % num;
	s_radio_last[voice][kind] = line;

	/* Instance 1 is the acknowledgement channel: a new line cuts the old one. */
	ALLEGRO_SAMPLE_INSTANCE *si = s_instance[1];
	al_stop_sample_instance(si);

	if (!al_set_sample(si, s_radio[voice][kind][line]))
		return false;

	al_set_sample_instance_gain(si, sound_volume * volume);
	al_set_sample_instance_pan(si, ALLEGRO_AUDIO_PAN_NONE);
	al_play_sample_instance(si);
	return true;
}

/* After g_radio_voice_set has changed. */
void
AudioA5_ReloadRadioVoices(void)
{
	if (al_mixer == NULL)
		return;

	al_stop_sample_instance(s_instance[1]);
	al_set_sample(s_instance[1], NULL);
	AudioA5_UnloadRadioVoices();
	AudioA5_LoadRadioVoices(g_dune_data_dir);
}

static void
AudioA5_UnloadRadioVoices(void)
{
	for (int v = 0; v < RADIO_MAX_VOICES; v++) {
		for (int k = 0; k < RADIO_NUM_KINDS; k++) {
			for (int i = 0; i < s_radio_lines[v][k]; i++) {
				al_destroy_sample(s_radio[v][k][i]);
				s_radio[v][k][i] = NULL;
			}
			s_radio_lines[v][k] = 0;
		}
	}

	s_radio_voices = 0;
}

/*--------------------------------------------------------------*/

/* Sandstorm wind: a quiet looping sound on a channel of its own, whose volume
 * follows the strength of the storm.
 */

static ALLEGRO_SAMPLE *s_wind_sample = NULL;
static ALLEGRO_SAMPLE_INSTANCE *s_wind_instance = NULL;

void
AudioA5_LoadWind(const char *dataDir)
{
	char path[1024];
	snprintf(path, sizeof(path), "%ssfx/sandstorm_wind.wav", dataDir);

	s_wind_sample = al_load_sample(path);
	if (s_wind_sample == NULL || al_mixer == NULL)
		return;

	s_wind_instance = al_create_sample_instance(s_wind_sample);
	if (s_wind_instance == NULL)
		return;

	al_set_sample_instance_playmode(s_wind_instance, ALLEGRO_PLAYMODE_LOOP);
	al_attach_sample_instance_to_mixer(s_wind_instance, al_mixer);
}

void
AudioA5_SetWind(float volume)
{
	if (s_wind_instance == NULL)
		return;

	if (volume <= 0.001f) {
		if (al_get_sample_instance_playing(s_wind_instance))
			al_stop_sample_instance(s_wind_instance);
		return;
	}

	al_set_sample_instance_gain(s_wind_instance, sound_volume * volume);
	al_set_sample_instance_pan(s_wind_instance, ALLEGRO_AUDIO_PAN_NONE);

	if (!al_get_sample_instance_playing(s_wind_instance))
		al_play_sample_instance(s_wind_instance);
}

static void
AudioA5_UnloadWind(void)
{
	al_destroy_sample_instance(s_wind_instance);
	s_wind_instance = NULL;
	al_destroy_sample(s_wind_sample);
	s_wind_sample = NULL;
}

/*--------------------------------------------------------------*/

/* The thump of a thumper: a short, low thud, made here rather than loaded. */

static ALLEGRO_SAMPLE *s_thump;
static ALLEGRO_SAMPLE_INSTANCE *s_thumpInstance;

static void
AudioA5_MakeThump(void)
{
	const int frames = SRATE / 6;
	int16_t *pcm = (int16_t *)al_malloc(sizeof(int16_t) * frames);
	uint32_t noise = 0x1234567u;

	if (pcm == NULL)
		return;

	for (int i = 0; i < frames; i++) {
		const float t = (float)i / SRATE;
		const float env = expf(-t * 28.0f) * fminf(1.0f, t * 900.0f);
		/* A thud falling from 95 to 45 Hz, with a little grit of sand in it. */
		const float phase = 2.0f * 3.14159265f * (45.0f * t + 50.0f * (1.0f - expf(-t * 30.0f)) / 30.0f);

		noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;

		const float grit = ((float)(noise & 0xFFFF) / 32768.0f - 1.0f) * expf(-t * 60.0f) * 0.12f;
		const float v = (sinf(phase) * 0.9f + grit) * env;

		pcm[i] = (int16_t)(v * 26000.0f);
	}

	s_thump = al_create_sample(pcm, frames, SRATE, ALLEGRO_AUDIO_DEPTH_INT16, ALLEGRO_CHANNEL_CONF_1, true);
	if (s_thump == NULL) {
		al_free(pcm);
		return;
	}

	s_thumpInstance = al_create_sample_instance(s_thump);
	if (s_thumpInstance != NULL)
		al_attach_sample_instance_to_mixer(s_thumpInstance, al_mixer);
}

void
AudioA5_PlayThump(float volume, float pan)
{
	if (al_mixer == NULL)
		return;

	if (s_thump == NULL)
		AudioA5_MakeThump();
	if (s_thumpInstance == NULL)
		return;

	al_stop_sample_instance(s_thumpInstance);
	al_set_sample_instance_gain(s_thumpInstance, sound_volume * volume);
	al_set_sample_instance_pan(s_thumpInstance, pan);
	al_play_sample_instance(s_thumpInstance);
}

static void
AudioA5_FreeThump(void)
{
	if (s_thumpInstance != NULL)
		al_destroy_sample_instance(s_thumpInstance);
	if (s_thump != NULL)
		al_destroy_sample(s_thump);
	s_thumpInstance = NULL;
	s_thump = NULL;
}

// libnds sound channels on Wii U AX voices.
//
// The engine's audio layer (audio/aehardware.cpp, game/intro.cpp) drives the
// 16 DS mixer channels with soundPlaySampleChannel / soundSet* / soundKill.
// Each channel is one AX voice here, output to the TV and the GamePad:
//   PCM8   -> AX LPCM8 (signed 8 bit, played from the engine's buffer)
//   PCM16  -> AX LPCM16 (native big-endian samples, played in place: looping
//             rings that the engine refills keep working)
//   ADPCM  -> the DS IMA-ADPCM block is decoded to PCM16 when it starts
//             (AX's ADPCM is the GameCube DSP format, not IMA); loop points
//             are kept in samples.
// Volume 0..127 x master 0..127, pan 0 (left) .. 64 .. 127 (right) as on the
// DS (linear pan law of the DS mixer), frequency in Hz via the AX resampler.

#include <nds.h>

#include <stdlib.h>
#include <malloc.h>
#include <string.h>

#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>

#include "platform/wiiu/wiiu_platform.h"

namespace {

constexpr int CHANNELS = 16;

struct Chan {
	AXVoice* voice;
	int16_t* decoded;        // ADPCM -> PCM16 buffer (owned)
	uint32_t decodedSamples;
	u8 volume, pan;
	bool paused;
};

Chan s_ch[CHANNELS];
bool s_enabled;
u8 s_master = 127;
float s_outRate = 48000.0f;

void stopVoice(Chan& c) {
	if (!c.voice) return;
	AXVoiceBegin(c.voice);
	AXSetVoiceState(c.voice, AX_VOICE_STATE_STOPPED);
	AXVoiceEnd(c.voice);
}

void applyMix(Chan& c) {
	if (!c.voice) return;
	// DS mixer: volume * master, linear pan (left = 127 - pan, right = pan)
	const uint32_t v = (uint32_t)c.volume * s_master;   // 0..16129
	const uint32_t left = v * (127u - (c.pan > 127 ? 127 : c.pan)) / 127u;
	const uint32_t right = v * (c.pan > 127 ? 127u : c.pan) / 127u;
	auto ax = [](uint32_t x) { return (uint16_t)(x * 0x8000u / 16129u); };   // 0x8000 = 1.0
	AXVoiceDeviceMixData mix[6];
	memset(mix, 0, sizeof mix);
	mix[0].bus[0].volume = ax(left);
	mix[1].bus[0].volume = ax(right);
	AXVoiceVeData ve = { 0x8000, 0 };
	AXVoiceBegin(c.voice);
	AXSetVoiceVe(c.voice, &ve);
	AXSetVoiceDeviceMix(c.voice, AX_DEVICE_TYPE_TV, 0, mix);
	AXSetVoiceDeviceMix(c.voice, AX_DEVICE_TYPE_DRC, 0, mix);
	AXVoiceEnd(c.voice);
}

// DS IMA-ADPCM: header word = initial sample (s16) + step index, then 4-bit
// codes, low nibble first (GBATEK "DS Sound").
uint32_t decodeImaAdpcm(const uint8_t* src, uint32_t bytes, int16_t* out) {
	static const int16_t k_step[89] = {
		7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
		31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
		130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
		544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
		2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
		9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
	};
	static const int8_t k_index[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
	if (bytes < 4) return 0;
	// ADPCM blocks are a byte stream: the Wii U asset converter leaves them in
	// DS order, so the header word stays little-endian
	int pcm = (int16_t)(src[0] | src[1] << 8);
	int index = src[2] | src[3] << 8;
	if (index > 88) index = 88;
	uint32_t n = 0;
	for (uint32_t i = 4; i < bytes; i++) {
		for (int half = 0; half < 2; half++) {
			const int code = half ? src[i] >> 4 : src[i] & 15;
			const int step = k_step[index];
			int diff = step >> 3;
			if (code & 1) diff += step >> 2;
			if (code & 2) diff += step >> 1;
			if (code & 4) diff += step;
			pcm += (code & 8) ? -diff : diff;
			pcm = pcm < -32767 ? -32767 : pcm > 32767 ? 32767 : pcm;
			index += k_index[code & 7];
			index = index < 0 ? 0 : index > 88 ? 88 : index;
			out[n++] = (int16_t)pcm;
		}
	}
	return n;
}

int freeChannel() {
	for (int i = CHANNELS - 1; i >= 0; i--)
		if (!s_ch[i].voice || !AXIsVoiceRunning(s_ch[i].voice)) return i;
	return -1;
}

}   // namespace

void soundEnable(void) {
	if (s_enabled) return;
	if (!AXIsInit()) {
		AXInitParams params;
		memset(&params, 0, sizeof params);
		params.renderer = AX_INIT_RENDERER_48KHZ;
		params.pipeline = AX_INIT_PIPELINE_SINGLE;
		AXInitWithParams(&params);
	}
	s_outRate = (float)AXGetInputSamplesPerSec();
	if (s_outRate <= 0.0f) s_outRate = 48000.0f;
	for (int i = 0; i < CHANNELS; i++) {
		s_ch[i].voice = AXAcquireVoice(25, nullptr, nullptr);
		if (!s_ch[i].voice) wiiu::log("sound: AXAcquireVoice failed for channel %d", i);
	}
	s_enabled = true;
	wiiu::log("sound: AX up, %d Hz, %d channels", (int)s_outRate, CHANNELS);
}

void soundDisable(void) {
	for (Chan& c : s_ch) stopVoice(c);
}

void soundSetMasterVolume(u8 volume) {
	s_master = volume > 127 ? 127 : volume;
	for (Chan& c : s_ch) applyMix(c);
}

int soundPlaySampleChannel(int channel, const void* data, SoundFormat format, u32 dataSize, u16 freq, u8 volume,
                           u8 pan, bool loop, u16 loopPoint) {
	if (!s_enabled) soundEnable();
	if (channel < 0 || channel >= CHANNELS || !data || !dataSize) return -1;
	Chan& c = s_ch[channel];
	if (!c.voice) return -1;
	stopVoice(c);

	AXVoiceOffsets off;
	memset(&off, 0, sizeof off);
	uint32_t samples = 0, loopSample = 0;
	switch (format) {
	case SoundFormat_8Bit:
		off.dataType = AX_VOICE_FORMAT_LPCM8;
		off.data = data;
		samples = dataSize;
		loopSample = (uint32_t)loopPoint * 4;
		break;
	case SoundFormat_16Bit:
		off.dataType = AX_VOICE_FORMAT_LPCM16;
		off.data = data;
		samples = dataSize / 2;
		loopSample = (uint32_t)loopPoint * 2;
		break;
	case SoundFormat_ADPCM: {
		const uint32_t need = (dataSize > 4 ? dataSize - 4 : 0) * 2;
		if (need > c.decodedSamples) {
			free(c.decoded);
			c.decoded = (int16_t*)memalign(64, need * 2);
			c.decodedSamples = c.decoded ? need : 0;
		}
		if (!c.decoded) return -1;
		samples = decodeImaAdpcm((const uint8_t*)data, dataSize, c.decoded);
		DCFlushRange(c.decoded, samples * 2);
		off.dataType = AX_VOICE_FORMAT_LPCM16;
		off.data = c.decoded;
		// loop point in words; ADPCM: word 0 is the header, 8 samples per word
		loopSample = loopPoint ? ((uint32_t)loopPoint - 1) * 8 : 0;
		break;
	}
	default:
		return -1;   // PSG / noise channels are not used by the engine
	}
	if (!samples) return -1;
	if (format != SoundFormat_ADPCM) DCFlushRange((void*)data, dataSize);
	off.endOffset = samples - 1;
	off.currentOffset = 0;
	off.loopingEnabled = loop ? AX_VOICE_LOOP_ENABLED : AX_VOICE_LOOP_DISABLED;
	off.loopOffset = loop && loopSample < samples ? loopSample : 0;

	c.volume = volume > 127 ? 127 : volume;
	c.pan = pan > 127 ? 127 : pan;
	c.paused = false;
	AXVoiceBegin(c.voice);
	AXSetVoiceType(c.voice, AX_VOICE_TYPE_UNKNOWN);
	AXSetVoiceOffsets(c.voice, &off);
	AXSetVoiceSrcType(c.voice, AX_VOICE_SRC_TYPE_LINEAR);
	AXSetVoiceSrcRatio(c.voice, (float)freq / s_outRate);
	AXVoiceEnd(c.voice);
	applyMix(c);
	AXVoiceBegin(c.voice);
	AXSetVoiceState(c.voice, AX_VOICE_STATE_PLAYING);
	AXVoiceEnd(c.voice);
	return channel;
}

int soundPlaySample(const void* data, SoundFormat format, u32 dataSize, u16 freq, u8 volume, u8 pan, bool loop,
                    u16 loopPoint) {
	if (!s_enabled) soundEnable();
	const int ch = freeChannel();
	if (ch < 0) return -1;
	return soundPlaySampleChannel(ch, data, format, dataSize, freq, volume, pan, loop, loopPoint);
}

void soundSetVolume(int soundId, u8 volume) {
	if (soundId < 0 || soundId >= CHANNELS) return;
	s_ch[soundId].volume = volume > 127 ? 127 : volume;
	applyMix(s_ch[soundId]);
}

void soundSetPan(int soundId, u8 pan) {
	if (soundId < 0 || soundId >= CHANNELS) return;
	s_ch[soundId].pan = pan > 127 ? 127 : pan;
	applyMix(s_ch[soundId]);
}

void soundSetFreq(int soundId, u16 freq) {
	if (soundId < 0 || soundId >= CHANNELS || !s_ch[soundId].voice) return;
	AXVoiceBegin(s_ch[soundId].voice);
	AXSetVoiceSrcRatio(s_ch[soundId].voice, (float)freq / s_outRate);
	AXVoiceEnd(s_ch[soundId].voice);
}

void soundKill(int soundId) {
	if (soundId < 0 || soundId >= CHANNELS) return;
	stopVoice(s_ch[soundId]);
}

void soundPause(int soundId) {
	if (soundId < 0 || soundId >= CHANNELS || !s_ch[soundId].voice) return;
	stopVoice(s_ch[soundId]);
	s_ch[soundId].paused = true;
}

void soundResume(int soundId) {
	if (soundId < 0 || soundId >= CHANNELS || !s_ch[soundId].voice || !s_ch[soundId].paused) return;
	AXVoiceBegin(s_ch[soundId].voice);
	AXSetVoiceState(s_ch[soundId].voice, AX_VOICE_STATE_PLAYING);
	AXVoiceEnd(s_ch[soundId].voice);
	s_ch[soundId].paused = false;
}

// DEBUG audio tests record the DS mixer with the capture units; the AX final
// mix capture is not wired yet (PORTING_PLAN_WIIU.md, pending): report failure
// so the tests say so instead of writing silent WAVs.
int soundCaptureStart(void* buffer, u16 length, int sndcapChannel, bool addCapToChannel, bool sourceIsMixer,
                      bool repeat, SoundCaptureFormat format) {
	(void)buffer;
	(void)length;
	(void)addCapToChannel;
	(void)sourceIsMixer;
	(void)repeat;
	(void)format;
	wiiu::log("sound: capture unit %d not available on Wii U", sndcapChannel);
	return -1;
}

void soundCaptureStop(int sndcapChannel) { (void)sndcapChannel; }

#pragma once

#include "godot_version.h"

#include <cstdint>
#include <mutex>
#include <vector>

// Mixes on the thread of the front end, as much for each picture as it lasts.
class AudioDriverLibretro : public AudioDriver {
	std::recursive_mutex mutex;
	std::vector<int32_t> mixed;
	std::vector<int16_t> samples;
	bool is_active = false;

public:
	const char *get_name() const override { return "Libretro"; }

	Error init() override;
	void start() override;
	int get_mix_rate() const override;
	SpeakerMode get_speaker_mode() const override { return SPEAKER_MODE_STEREO; }

	void lock() override;
	void unlock() override;
	void finish() override;

	void give_sound();
};

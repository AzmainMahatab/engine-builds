#pragma once

#include "godot_version.h"

#include <cstdint>
#include <mutex>
#include <vector>

// Mixes whenever the front end asks for sound, on whichever thread that is, so a picture that takes long is not heard.
// For a front end that never asks it mixes as much for each picture as that lasts.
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

	// Offers the front end to ask. Before the game is loaded.
	static void offer();

	// Mixes the sound of one picture and gives it to the front end.
	void give();
	void give_with_picture();
};

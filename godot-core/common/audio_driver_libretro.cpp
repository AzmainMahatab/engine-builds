#include "audio_driver_libretro.h"

#include "libretro_host.h"

namespace {
constexpr int CHANNELS = 2;
constexpr int FRAMES = libretro::SAMPLE_RATE / libretro::FRAMES_PER_SECOND;
} // namespace

Error AudioDriverLibretro::init() {
	mixed.resize(FRAMES * CHANNELS);
	samples.resize(FRAMES * CHANNELS);
	return OK;
}

void AudioDriverLibretro::start() {
	is_active = true;
}

int AudioDriverLibretro::get_mix_rate() const {
	return libretro::SAMPLE_RATE;
}

void AudioDriverLibretro::lock() {
	mutex.lock();
}

void AudioDriverLibretro::unlock() {
	mutex.unlock();
}

void AudioDriverLibretro::finish() {
	is_active = false;
}

void AudioDriverLibretro::give_sound() {
	if (!is_active) {
		return;
	}
	lock();
	audio_server_process(FRAMES, mixed.data());
	unlock();
	for (std::size_t i = 0; i < mixed.size(); i++) {
		samples[i] = mixed[i] >> 16;
	}
	libretro::host.samples(samples.data(), FRAMES);
}

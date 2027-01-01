#include "audio_driver_libretro.h"

#include "libretro_host.h"

namespace {
constexpr int CHANNELS = 2;
// A sixtieth of a second, however many pictures the game makes.
constexpr int FRAMES = libretro::SAMPLE_RATE / 60;

// Why with a lock of its own: Godot makes and ends its driver on another thread than the one that asks.
std::mutex asking;
AudioDriverLibretro *asked = nullptr;
bool may_ask = false;

void make_sound() {
	std::lock_guard<std::mutex> guard(asking);
	if (asked) {
		asked->give();
	}
}

void set_wanted(bool) {}
} // namespace

Error AudioDriverLibretro::init() {
	mixed.resize(FRAMES * CHANNELS);
	samples.resize(FRAMES * CHANNELS);
	return OK;
}

void AudioDriverLibretro::offer() {
	static libretro::AudioCallback callback = { make_sound, set_wanted };
	may_ask = libretro::host.environment(libretro::SET_AUDIO_CALLBACK, &callback);
}

void AudioDriverLibretro::start() {
	is_active = true;
	if (may_ask) {
		std::lock_guard<std::mutex> guard(asking);
		asked = this;
	}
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
	std::lock_guard<std::mutex> guard(asking);
	asked = nullptr;
	is_active = false;
}

void AudioDriverLibretro::give_with_picture() {
	if (!is_active || may_ask) {
		return;
	}
	owed += libretro::SAMPLE_RATE / libretro::host.frames_per_second;
	for (; owed >= FRAMES; owed -= FRAMES) {
		give();
	}
}

void AudioDriverLibretro::give() {
	lock();
	audio_server_process(FRAMES, mixed.data());
	unlock();
	for (std::size_t i = 0; i < mixed.size(); i++) {
		samples[i] = mixed[i] >> 16;
	}
	libretro::host.samples(samples.data(), FRAMES);
}

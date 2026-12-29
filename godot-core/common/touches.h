#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace libretro {

// A finger on the screen, as the front end tells it.
struct Touch {
	std::int16_t landing = 0; // Another number each time that a finger comes down. 0 for none.
	float x = 0;
	float y = 0;
};

constexpr std::size_t TOUCHES = 10;

// What changed with the fingers since the last picture, for a game that takes each of them.
class Touches {
	static constexpr std::uint64_t DOUBLE_TAP_MS = 400; // As long as for a double click.
	static constexpr float DOUBLE_TAP_WAY = 0.1f; // Of the height of the window: a finger meets no place as exactly as a mouse.

	struct Finger {
		Touch touch;
		// Came down for something else than the game's fingers, and stays without a meaning until it is lifted.
		bool is_muted = false;
	};
	// Its place here is the number that the game knows it by.
	Finger fingers[TOUCHES];

	struct Tap {
		bool is_there = false;
		std::uint64_t at_ms = 0;
		float x = 0;
		float y = 0;
	};
	Tap last_tap;

public:
	enum class Kind {
		DOWN,
		DRAWN,
		UP,
	};

	struct Change {
		int finger;
		Kind kind;
		float x;
		float y;
		float way_x;
		float way_y;
		bool is_double;
	};

	bool is_touched() const {
		for (const Finger &finger : fingers) {
			if (finger.touch.landing) {
				return true;
			}
		}
		return false;
	}

	// Muted, the game hears that its fingers are lifted, and of none that comes down.
	template <typename Tell>
	void follow(std::uint64_t p_now_ms, const Touch (&p_touches)[TOUCHES], bool p_is_muted, float p_height, Tell p_tell) {
		bool is_known[TOUCHES] = {};
		for (std::size_t at = 0; at < TOUCHES; at++) {
			Finger &finger = fingers[at];
			if (!finger.touch.landing) {
				continue;
			}
			const Touch before = finger.touch;
			const bool was_muted = finger.is_muted;
			Touch now;
			for (std::size_t told = 0; told < TOUCHES; told++) {
				if (p_touches[told].landing == before.landing) {
					now = p_touches[told];
					is_known[told] = true;
				}
			}
			finger.touch = now;
			finger.is_muted = was_muted || p_is_muted;
			if (was_muted) {
				continue;
			}
			if (!now.landing || p_is_muted) {
				p_tell(Change{ int(at), Kind::UP, before.x, before.y, 0, 0, false });
			} else if (now.x != before.x || now.y != before.y) {
				p_tell(Change{ int(at), Kind::DRAWN, now.x, now.y, now.x - before.x, now.y - before.y, false });
			}
		}
		for (std::size_t told = 0; told < TOUCHES; told++) {
			if (p_touches[told].landing && !is_known[told]) {
				land(p_now_ms, p_touches[told], p_is_muted, p_height, p_tell);
			}
		}
	}

private:
	template <typename Tell>
	void land(std::uint64_t p_now_ms, const Touch &p_touch, bool p_is_muted, float p_height, Tell p_tell) {
		for (std::size_t at = 0; at < TOUCHES; at++) {
			Finger &finger = fingers[at];
			if (finger.touch.landing) {
				continue;
			}
			finger.touch = p_touch;
			finger.is_muted = p_is_muted;
			if (!p_is_muted) {
				p_tell(Change{ int(at), Kind::DOWN, p_touch.x, p_touch.y, 0, 0, take_tap(p_now_ms, p_touch, p_height) });
			}
			return;
		}
	}

	// Whether it is the second one of a double tap.
	bool take_tap(std::uint64_t p_now_ms, const Touch &p_touch, float p_height) {
		const bool is_double = last_tap.is_there && p_now_ms - last_tap.at_ms < DOUBLE_TAP_MS &&
				std::hypot(p_touch.x - last_tap.x, p_touch.y - last_tap.y) < DOUBLE_TAP_WAY * p_height;
		// Why none after a double one: a third tap is a new first one.
		last_tap.is_there = !is_double;
		last_tap.at_ms = p_now_ms;
		last_tap.x = p_touch.x;
		last_tap.y = p_touch.y;
		return is_double;
	}
};

} // namespace libretro

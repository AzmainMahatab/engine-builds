#pragma once

#include <cmath>
#include <cstdint>

namespace libretro {

// A finger in place of a captured mouse, with which a game looks around: drawing it over the screen looks, a tap is a click,
// holding it still holds the left button, and a second finger holds the right one.
class FingerLook {
	static constexpr std::uint64_t HOLD_MS = 400; // As long as Android waits.
	static constexpr std::uint64_t CLICK_MS = 50; // Long enough for a game to see it in one of its steps.
	static constexpr float STILL = 0.02f; // Of the height of the window: a finger never lies quite still.

	int fingers = 0;
	float x = 0;
	float y = 0;
	float way = 0;
	std::uint64_t since_ms = 0;
	std::uint64_t click_until_ms = 0;
	bool is_held = false;
	// Whether this touch can no longer become a click.
	bool is_spent = false;

public:
	struct Look {
		// Not with a mouse, whose buttons are its own.
		bool is_by_finger = false;
		float x = 0;
		float y = 0;
		bool is_left_held = false;
		bool is_right_held = false;
	};

	Look follow(std::uint64_t p_now_ms, int p_fingers, float p_x, float p_y, float p_height) {
		Look look;
		if (p_fingers > 0 && fingers == 0) {
			since_ms = p_now_ms;
			way = 0;
			is_spent = false;
		} else if (p_fingers > 0 && p_fingers == fingers) {
			look.x = p_x - x;
			look.y = p_y - y;
			way += std::hypot(look.x, look.y);
			is_spent = is_spent || way > STILL * p_height;
		} else if (p_fingers == 0 && fingers > 0) {
			if (!is_spent && !is_held) {
				click_until_ms = p_now_ms + CLICK_MS;
			}
			is_held = false;
		}
		// Why nothing is looked at when their number changes: another finger can be the first one then, at another place.
		is_spent = is_spent || p_fingers > 1;
		is_held = is_held || (p_fingers == 1 && !is_spent && p_now_ms - since_ms >= HOLD_MS);
		fingers = p_fingers;
		x = p_x;
		y = p_y;
		look.is_left_held = is_held || p_now_ms < click_until_ms;
		look.is_right_held = fingers > 1;
		look.is_by_finger = fingers > 0 || look.is_left_held;
		return look;
	}

	// What was touched until now had another meaning, so no click comes from it.
	void forget() {
		click_until_ms = 0;
		is_held = false;
		is_spent = true;
	}
};

} // namespace libretro

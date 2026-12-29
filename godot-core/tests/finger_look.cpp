// g++ -std=c++17 -I godot-core/common godot-core/tests/finger_look.cpp -o finger_look && ./finger_look
#include "finger_look.h"

#include <cstdio>
#include <cstdlib>

using libretro::FingerLook;

static void check(bool p_is_so, const char *p_what) {
	if (!p_is_so) {
		std::fprintf(stderr, "not so: %s\n", p_what);
		std::exit(1);
	}
}

static constexpr float HEIGHT = 720;

static void a_tap_is_one_click_and_does_not_look() {
	FingerLook finger;
	finger.follow(0, 0, 100, 100, HEIGHT);
	const auto down = finger.follow(1000, 1, 900, 500, HEIGHT);
	check(down.is_by_finger && down.x == 0 && down.y == 0 && !down.is_left_held, "a finger that comes down elsewhere looks nowhere");
	const auto up = finger.follow(1100, 0, 900, 500, HEIGHT);
	check(up.is_by_finger && up.is_left_held, "a tap clicks");
	const auto later = finger.follow(1200, 0, 900, 500, HEIGHT);
	check(!later.is_left_held && !later.is_by_finger, "the click ends");
}

static void drawing_looks_and_does_not_click() {
	FingerLook finger;
	finger.follow(1000, 1, 100, 100, HEIGHT);
	const auto drawn = finger.follow(1016, 1, 150, 90, HEIGHT);
	check(drawn.x == 50 && drawn.y == -10, "it looks as far as the finger went");
	check(!finger.follow(2000, 1, 150, 90, HEIGHT).is_left_held, "a rest on the way holds nothing");
	check(!finger.follow(2016, 0, 150, 90, HEIGHT).is_left_held, "its end is no click");
}

static void holding_still_holds_the_left_button_also_while_looking() {
	FingerLook finger;
	finger.follow(1000, 1, 100, 100, HEIGHT);
	check(finger.follow(1400, 1, 103, 100, HEIGHT).is_left_held, "a finger that nearly rests holds it");
	const auto drawn = finger.follow(1416, 1, 203, 100, HEIGHT);
	check(drawn.is_left_held && drawn.x == 100, "it stays held");
	check(!finger.follow(1432, 0, 203, 100, HEIGHT).is_left_held, "it is let go with the finger");
}

static void a_second_finger_holds_the_right_button_only() {
	FingerLook finger;
	finger.follow(1000, 1, 100, 100, HEIGHT);
	const auto both = finger.follow(1016, 2, 100, 100, HEIGHT);
	check(both.is_right_held && !both.is_left_held, "the second is the right one");
	const auto other = finger.follow(1032, 1, 900, 500, HEIGHT);
	check(other.x == 0 && other.y == 0 && !other.is_right_held, "the finger that stays looks from where it is");
	check(!finger.follow(1048, 0, 900, 500, HEIGHT).is_left_held, "no click follows");
}

static void a_tap_on_a_button_that_starts_the_looking_is_no_click() {
	FingerLook finger;
	finger.follow(1000, 1, 100, 100, HEIGHT);
	finger.forget();
	check(!finger.follow(1600, 1, 100, 100, HEIGHT).is_left_held, "it does not hold the button either");
	finger.follow(1616, 0, 100, 100, HEIGHT);
	finger.forget();
	check(!finger.follow(1632, 0, 100, 100, HEIGHT).is_left_held, "nor when it was lifted before");
	finger.follow(1700, 1, 100, 100, HEIGHT);
	check(finger.follow(1750, 0, 100, 100, HEIGHT).is_left_held, "the next tap clicks");
}

int main() {
	a_tap_is_one_click_and_does_not_look();
	drawing_looks_and_does_not_click();
	holding_still_holds_the_left_button_also_while_looking();
	a_second_finger_holds_the_right_button_only();
	a_tap_on_a_button_that_starts_the_looking_is_no_click();
	std::puts("finger_look: all as it should be");
}
